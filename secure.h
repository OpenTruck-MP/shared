// The secure login and the seal on every packet after it (PROTOCOL.md "Secure login"), the same code on both sides. Needs monocypher.
//
// A signed Diffie-Hellman exchange in the shape of SIGMA-I (Krawczyk 2003), the way TLS 1.3 and IKEv2 log in:
//   1. JOIN          the client's X25519 key for this session (after the server's cookie showed that it is at that address)
//   2. SECURE_HELLO  the server's key for this session, its lasting key, and its signature over 1 and 2
//   3. SECURE_AUTH   the player's key and signature over 1 and 2, encrypted so only this server can read them
// Both signatures cover both session keys and the server's lasting key. A server that passes on another server's hello gets a
// signature that is only good for that other server, and never learns the session keys.
//
// After that each packet ends with a counter and a tag against changes, fakes and repeats, and everything after its header is
// encrypted. Both sides say in 1 and 2 that they can do that. With one that can't the packets only get the counter and the tag.
#pragma once
#include <stdint.h>
#include <string.h>

#include "monocypher.h"
#include "otp.h"

namespace secure {

constexpr int KEY = 32, HASH = 64;
constexpr int HELLO_SIGNED = otp::AUTH_SIG_SIZE;  // where the signed part of a SECURE_HELLO starts
constexpr char DOMAIN_TEXT[] = "opentruck-secure-v1";
constexpr char SERVER_SIGNS[] = "opentruck-secure-v1 server";
constexpr char CLIENT_SIGNS[] = "opentruck-secure-v1 client";

struct traffic_key {
    uint8_t key[KEY];
    uint64_t next = 1;  // counter of the next packet we seal
};
// Which counters came already. UDP reorders packets, so older ones within WINDOW are fine, once.
struct replay_window {
    static constexpr int WINDOW = 2048;
    uint64_t newest = 0;
    uint64_t seen[WINDOW / 64] = {};
    bool fresh(uint64_t counter) const {
        if (!counter || counter + WINDOW <= newest) return false;
        if (counter > newest) return true;
        return !(seen[counter % WINDOW / 64] >> (counter % 64) & 1);
    }
    void mark(uint64_t counter) {  // only after the tag was right
        if (counter > newest) {
            if (counter - newest >= WINDOW) memset(seen, 0, sizeof seen);
            else
                for (uint64_t at = newest + 1; at < counter; at++) seen[at % WINDOW / 64] &= ~(1ull << (at % 64));
            newest = counter;
        }
        seen[counter % WINDOW / 64] |= 1ull << (counter % 64);
    }
};
struct session {
    traffic_key out, in;
    replay_window replay;
    bool encrypted = false;
};

// 1 and 2 as both sides saw them. join: the whole JOIN body, with the cookie taken as zeros (it changes between repeats).
// hello: the SECURE_HELLO body after the signature, also bytes that newer servers add.
inline bool transcript(const uint8_t *join, int join_len, int cookie_at, const uint8_t *hello, int hello_len, uint8_t out[HASH]) {
    if (join_len < 0 || join_len > otp::MAX_PACKET || cookie_at < 0 || cookie_at + otp::COOKIE_SIZE > join_len || hello_len < 0) return false;
    uint8_t clean[otp::MAX_PACKET];
    memcpy(clean, join, (size_t)join_len);
    memset(clean + cookie_at, 0, otp::COOKIE_SIZE);
    uint8_t size[2] = {(uint8_t)join_len, (uint8_t)(join_len >> 8)};
    crypto_blake2b_ctx hash;
    crypto_blake2b_init(&hash, HASH);
    crypto_blake2b_update(&hash, (const uint8_t *)DOMAIN_TEXT, sizeof DOMAIN_TEXT);  // with its NUL
    crypto_blake2b_update(&hash, size, sizeof size);
    crypto_blake2b_update(&hash, clean, (size_t)join_len);
    crypto_blake2b_update(&hash, hello, (size_t)hello_len);
    crypto_blake2b_final(&hash, out);
    return true;
}
template <size_t N>
inline void signed_text(const char (&domain)[N], const uint8_t both[HASH], uint8_t out[N + HASH]) {  // the domain with its NUL
    memcpy(out, domain, N);
    memcpy(out + N, both, HASH);
}
inline void sign_hello(const uint8_t secret_key[64], const uint8_t both[HASH], uint8_t signature[64]) {
    uint8_t text[sizeof SERVER_SIGNS + HASH];
    signed_text(SERVER_SIGNS, both, text);
    crypto_eddsa_sign(signature, secret_key, text, sizeof text);
}
inline bool hello_ok(const uint8_t server_key[KEY], const uint8_t both[HASH], const uint8_t signature[64]) {
    uint8_t text[sizeof SERVER_SIGNS + HASH];
    signed_text(SERVER_SIGNS, both, text);
    return crypto_eddsa_check(signature, server_key, text, sizeof text) == 0;
}

// The secret both sides end up with. False: the other side sent a key that gives a known result (all zero).
inline bool shared_secret(const uint8_t own_secret[KEY], const uint8_t client_public[KEY], const uint8_t server_public[KEY], bool we_are_server,
                          const uint8_t both[HASH], uint8_t master[HASH]) {
    uint8_t raw[KEY], zero[KEY] = {}, text[KEY * 3];
    crypto_x25519(raw, own_secret, we_are_server ? client_public : server_public);
    bool ok = crypto_verify32(raw, zero) != 0;
    memcpy(text, raw, KEY);
    memcpy(text + KEY, client_public, KEY);
    memcpy(text + KEY * 2, server_public, KEY);
    crypto_blake2b_keyed(master, HASH, both, HASH, text, sizeof text);
    crypto_wipe(raw, sizeof raw);
    crypto_wipe(text, sizeof text);
    return ok;
}
inline void derive(const uint8_t master[HASH], const char *label, const uint8_t *context, size_t context_len, uint8_t key[KEY]) {
    crypto_blake2b_ctx hash;
    crypto_blake2b_keyed_init(&hash, KEY, master, HASH);
    crypto_blake2b_update(&hash, (const uint8_t *)label, strlen(label) + 1);
    crypto_blake2b_update(&hash, context, context_len);
    crypto_blake2b_final(&hash, key);
}

// SECURE_AUTH: tag, then the encrypted otp::secure_identity. One key, one message: a repeat has to be the same bytes, never
// encrypt a second one for the same hello.
constexpr int AUTH_SIZE = otp::SEAL_TAG_SIZE + (int)sizeof(otp::secure_identity);
inline void make_auth(const uint8_t master[HASH], const uint8_t both[HASH], const uint8_t secret_key[64], const uint8_t public_key[KEY],
                      const uint8_t password_proof[otp::AUTH_PASSWORD_SIZE], uint8_t out[AUTH_SIZE]) {
    otp::secure_identity identity;
    uint8_t text[sizeof CLIENT_SIGNS + HASH], key[KEY], nonce[24] = {};
    signed_text(CLIENT_SIGNS, both, text);
    memcpy(identity.key, public_key, KEY);
    crypto_eddsa_sign(identity.sig, secret_key, text, sizeof text);
    memcpy(identity.password, password_proof, sizeof identity.password);
    derive(master, "client auth", nullptr, 0, key);
    crypto_aead_lock(out + otp::SEAL_TAG_SIZE, out, key, nonce, both, HASH, (const uint8_t *)&identity, sizeof identity);
    crypto_wipe(key, sizeof key);
    crypto_wipe(&identity, sizeof identity);
}
// Newer clients may add bytes to the end of the identity. False: not from the client that sent this JOIN, or a wrong signature.
inline bool open_auth(const uint8_t master[HASH], const uint8_t both[HASH], const uint8_t *body, int body_len, otp::secure_identity *out) {
    uint8_t plain[otp::MAX_PACKET], text[sizeof CLIENT_SIGNS + HASH], key[KEY], nonce[24] = {};
    if (body_len < AUTH_SIZE || body_len > otp::MAX_PACKET) return false;
    derive(master, "client auth", nullptr, 0, key);
    int bad = crypto_aead_unlock(plain, body, key, nonce, both, HASH, body + otp::SEAL_TAG_SIZE, (size_t)(body_len - otp::SEAL_TAG_SIZE));
    crypto_wipe(key, sizeof key);
    if (bad) return false;
    memcpy(out, plain, sizeof *out);
    crypto_wipe(plain, sizeof plain);  // the proof of the password is in there
    signed_text(CLIENT_SIGNS, both, text);
    return crypto_eddsa_check(out->sig, out->key, text, sizeof text) == 0;
}

// Did the server say the packets will be encrypted? hello: the whole SECURE_HELLO body, after hello_ok().
inline bool hello_encrypts(const uint8_t *hello, int hello_len) {
    constexpr int AT = (int)sizeof(otp::secure_hello_body);
    return hello_len > AT && (hello[AT] & otp::HF_ENCRYPT);
}
// The keys for the packets. auth: the SECURE_AUTH body, so they also depend on who logged in. encrypted: what both agreed on.
inline void start(const uint8_t master[HASH], const uint8_t both[HASH], const uint8_t *auth, int auth_len, bool we_are_server, bool encrypted,
                  session *out) {
    uint8_t all[HASH];
    crypto_blake2b_ctx hash;
    crypto_blake2b_init(&hash, HASH);
    crypto_blake2b_update(&hash, both, HASH);
    crypto_blake2b_update(&hash, auth, (size_t)auth_len);
    crypto_blake2b_final(&hash, all);
    *out = session();
    out->encrypted = encrypted;
    derive(master, "client to server", all, HASH, we_are_server ? out->in.key : out->out.key);
    derive(master, "server to client", all, HASH, we_are_server ? out->out.key : out->in.key);
}

// What a packet is sealed with. The nonce is the counter, and the key only lives for one login and one direction. The header and the
// counter stay readable, but the tag covers them. Without encryption it covers the whole packet, as additional data to an empty text.
struct packet_seal {
    uint8_t nonce[24] = {}, readable[otp::MAX_PACKET + 4];
    size_t readable_len;
    int text_at, text_len;
    packet_seal(bool encrypted, uint32_t counter, const uint8_t *packet, int len) {
        uint8_t count[4] = {(uint8_t)counter, (uint8_t)(counter >> 8), (uint8_t)(counter >> 16), (uint8_t)(counter >> 24)};
        text_at = encrypted ? otp::HEADER_SIZE : len;
        text_len = len - text_at;
        memcpy(nonce, count, 4);
        memcpy(readable, packet, (size_t)text_at);
        memcpy(readable + text_at, count, 4);
        readable_len = (size_t)text_at + 4;
    }
};
// Encrypts the packet where it is and adds the counter and tag: `packet` needs SEAL_SIZE bytes of room after len. The new length,
// 0 = too short or long, or out of counters (after 4 billion packets, the session has to start again; a counter must never be used
// twice). One thread per session: two at the same time could get the same counter.
inline int seal(session &s, uint8_t *packet, int len) {
    if (len < otp::HEADER_SIZE || len > otp::MAX_PACKET - otp::SEAL_SIZE || s.out.next > 0xffffffffull) return 0;
    uint32_t counter = (uint32_t)s.out.next++;
    packet_seal with(s.encrypted, counter, packet, len);
    uint8_t *text = packet + with.text_at;
    crypto_aead_lock(text, packet + len + 4, s.out.key, with.nonce, with.readable, with.readable_len, text, (size_t)with.text_len);
    memcpy(packet + len, with.readable + with.text_at, 4);
    return len + otp::SEAL_SIZE;
}
// Checks and takes off counter and tag, and decrypts the packet where it is. The length without them, 0 = fake, changed or a repeat,
// then the packet is as it was.
inline int open(session &s, uint8_t *packet, int len) {
    if (len < otp::HEADER_SIZE + otp::SEAL_SIZE || len > otp::MAX_PACKET) return 0;
    int inner = len - otp::SEAL_SIZE;
    const uint8_t *count = packet + inner;
    uint32_t counter = count[0] | count[1] << 8 | count[2] << 16 | (uint32_t)count[3] << 24;
    if (!s.replay.fresh(counter)) return 0;
    packet_seal with(s.encrypted, counter, packet, inner);
    uint8_t *text = packet + with.text_at;
    if (crypto_aead_unlock(text, packet + inner + 4, s.in.key, with.nonce, with.readable, with.readable_len, text, (size_t)with.text_len)) return 0;
    s.replay.mark(counter);
    return inner;
}

// Packets that have no room for the seal (full ones from clients that don't seal) go as two SPLIT messages.
constexpr int SPLIT_DATA = otp::MAX_BODY - (int)sizeof(otp::split_head);
inline int split(const uint8_t *packet, int len, uint32_t id, uint32_t seq, uint8_t out[otp::MAX_SPLIT][otp::MAX_PACKET], int out_len[otp::MAX_SPLIT]) {
    otp::header header;
    memcpy(&header, packet, sizeof header);
    int first = len < SPLIT_DATA ? len : SPLIT_DATA;
    for (int part = 0; part < 2; part++) {
        otp::split_head head = {id, (uint8_t)part, 2};
        int size = part ? len - first : first, at = otp::write_header(out[part], otp::SPLIT, seq + (uint32_t)part, header.player);
        memcpy(out[part] + at, &head, sizeof head);
        memcpy(out[part] + at + sizeof head, packet + (part ? first : 0), (size_t)size);
        out_len[part] = at + (int)sizeof head + size;
    }
    return 2;
}
struct joiner {
    static constexpr int SLOTS = 8;
    struct slot {
        uint32_t id = 0;
        uint8_t have = 0;  // bit per part
        int len[otp::MAX_SPLIT] = {};
        uint8_t data[otp::MAX_SPLIT][SPLIT_DATA];
    };
    slot slots[SLOTS];
    int next = 0;
    // A SPLIT body. The whole packet's length once every part is there, else 0. `packet` holds MAX_PACKET.
    int add(const uint8_t *body, int body_len, uint8_t *packet) {
        otp::split_head head;
        int size = body_len - (int)sizeof head;
        if (size < 1 || size > SPLIT_DATA) return 0;
        memcpy(&head, body, sizeof head);
        if (head.parts != otp::MAX_SPLIT || head.part >= head.parts) return 0;
        slot *found = nullptr;
        for (auto &one : slots)
            if (one.have && one.id == head.id) found = &one;
        if (!found) {
            found = &slots[next];
            next = (next + 1) % SLOTS;
            found->id = head.id;
            found->have = 0;
        }
        memcpy(found->data[head.part], body + sizeof head, (size_t)size);
        found->len[head.part] = size;
        found->have |= (uint8_t)(1 << head.part);
        if (found->have != 3) return 0;
        found->have = 0;
        int total = found->len[0] + found->len[1];
        if (total > otp::MAX_PACKET) return 0;
        memcpy(packet, found->data[0], (size_t)found->len[0]);
        memcpy(packet + found->len[0], found->data[1], (size_t)found->len[1]);
        otp::header header;
        return otp::read_header(packet, total, &header) && header.type != otp::SPLIT ? total : 0;
    }
};

}  // namespace secure
