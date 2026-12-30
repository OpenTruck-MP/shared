// The recovery key (PROTOCOL.md "Recovery key"), the same code on both sides. Needs monocypher.
//
// A second key pair that vouches for a player key: "this player key is mine, since then". It's made from a code that the player
// keeps on paper, only the statement stays on the PC. Servers remember the recovery key of a player. When the same recovery key
// vouches for another player key later, that one takes over the account, and the one before is worth nothing there anymore.
#pragma once
#include <stdint.h>
#include <string.h>

#include "monocypher.h"
#include "otp.h"

namespace recovery {

constexpr int CODE_BYTES = 20;                                   // 160 random bits
constexpr int CODE_DIGITS = 36;                                  // 32 for those, 4 to notice typos
constexpr int CODE_TEXT = CODE_DIGITS + CODE_DIGITS / 4;         // in groups of 4, with the NUL
constexpr char DIGITS[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";    // Crockford's base32: no I, L, O or U
constexpr char SIGNS[] = "opentruck-recovery-v1";
constexpr char CODE_SEED[] = "opentruck-recovery-code-v1";

inline void check_digits(const uint8_t code[CODE_BYTES], uint8_t out[4]) {
    uint8_t hash[4];
    crypto_blake2b_keyed(hash, sizeof hash, (const uint8_t *)"check", 5, code, CODE_BYTES);
    for (int i = 0; i < 4; i++) out[i] = hash[i] & 31;
}
inline void code_text(const uint8_t code[CODE_BYTES], char out[CODE_TEXT]) {
    uint8_t digits[CODE_DIGITS];
    for (int i = 0; i < 32; i++) {
        int bit = i * 5, at = bit / 8, two = code[at] << 8 | (at + 1 < CODE_BYTES ? code[at + 1] : 0);
        digits[i] = (uint8_t)(two >> (11 - bit % 8) & 31);
    }
    check_digits(code, digits + 32);
    char *to = out;
    for (int i = 0; i < CODE_DIGITS; i++) {
        if (i && i % 4 == 0) *to++ = '-';
        *to++ = DIGITS[digits[i]];
    }
    *to = 0;
    crypto_wipe(digits, sizeof digits);
}
// What a person typed: spaces, dashes and small letters are fine, and O, I and L for the digits they look like.
inline bool code_read(const char *text, uint8_t code[CODE_BYTES]) {
    uint8_t digits[CODE_DIGITS], check[4];
    int count = 0;
    for (; *text; text++) {
        char c = *text >= 'a' && *text <= 'z' ? (char)(*text - 32) : *text;
        if (c == ' ' || c == '-' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        const char *digit = strchr(DIGITS, c);
        if (!digit || count == CODE_DIGITS) return false;
        digits[count++] = (uint8_t)(digit - DIGITS);
    }
    if (count != CODE_DIGITS) return false;
    memset(code, 0, CODE_BYTES);
    for (int i = 0; i < 160; i++)
        if (digits[i / 5] >> (4 - i % 5) & 1) code[i / 8] |= (uint8_t)(0x80 >> i % 8);
    check_digits(code, check);
    bool ok = !memcmp(check, digits + 32, 4);
    crypto_wipe(digits, sizeof digits);
    return ok;
}

inline void statement(const uint8_t player_key[32], uint64_t made, uint8_t out[sizeof SIGNS + 40]) {
    memcpy(out, SIGNS, sizeof SIGNS);  // with its NUL
    memcpy(out + sizeof SIGNS, player_key, 32);
    for (int i = 0; i < 8; i++) out[sizeof SIGNS + 32 + i] = (uint8_t)(made >> (8 * i));
}
// made: unix time. The newest statement wins.
inline void vouch(const uint8_t code[CODE_BYTES], const uint8_t player_key[32], uint64_t made, otp::recovery_set_body *out) {
    uint8_t seed[32], secret[64], text[sizeof SIGNS + 40];
    crypto_blake2b_keyed(seed, sizeof seed, code, CODE_BYTES, (const uint8_t *)CODE_SEED, sizeof CODE_SEED);
    crypto_eddsa_key_pair(secret, out->recovery_key, seed);  // wipes seed
    out->made = made;
    statement(player_key, made, text);
    crypto_eddsa_sign(out->sig, secret, text, sizeof text);
    crypto_wipe(secret, sizeof secret);
}
inline bool good(const otp::recovery_set_body &body, const uint8_t player_key[32]) {
    uint8_t text[sizeof SIGNS + 40];
    statement(player_key, body.made, text);
    return crypto_eddsa_check(body.sig, body.recovery_key, text, sizeof text) == 0;
}

}  // namespace recovery
