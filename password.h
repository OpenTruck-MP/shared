// The server password (docs/04 "Server password"), the same code on both sides. The password never goes over the network: the
// server sends a random salt with its challenge, both sides make a key from password + salt, and the client answers with a hash
// of that key, the challenge and its own player key. The key is slow to make on purpose (Argon2id): somebody who has that answer
// can only guess, and every guess costs that much. In the old login that's everyone who can see the join, for 8 MB a guess. The
// secure login (secure.h) encrypts the answer for the server and uses 64 MB. On the first join that can be somebody who takes the
// server's place, its key isn't known yet. Needs monocypher. The password only protects joining, the game traffic has its own keys.
#pragma once
#include <stdint.h>
#include <string.h>

#include <string>
#include <vector>

#include "monocypher.h"
#include "otp.h"

namespace password {
constexpr int KEY_SIZE = 32, MAX_LENGTH = 64;
constexpr uint32_t OLD_KB = 8192, OLD_PASSES = 3;                  // AUTH_PROOF
constexpr uint32_t SECURE_KB = 65536, SECURE_PASSES = 3;           // what our servers ask for in SECURE_HELLO
constexpr uint32_t MIN_KB = SECURE_KB, MAX_KB = 262144, MAX_PASSES = 10;  // clients refuse anything else
constexpr char DOMAIN_TEXT[] = "opentruck-password-v1";  // without the NUL

// Plain ASCII only: the same text has to give the same bytes on every PC, whatever its language.
inline bool text_ok(const std::string &text) {
    if (text.empty() || text.size() > MAX_LENGTH) return false;
    for (char c : text)
        if (c < ' ' || c > '~') return false;
    return true;
}
inline void make_key(const std::string &text, const uint8_t salt[otp::AUTH_SALT_SIZE], uint8_t key[KEY_SIZE], uint32_t kb, uint32_t passes) {
    crypto_argon2_config config = {};
    config.algorithm = CRYPTO_ARGON2_ID;
    config.nb_blocks = kb;
    config.nb_passes = passes;
    config.nb_lanes = 1;
    crypto_argon2_inputs inputs = {};
    inputs.pass = (const uint8_t *)text.data();
    inputs.pass_size = (uint32_t)text.size();
    inputs.salt = salt;
    inputs.salt_size = otp::AUTH_SALT_SIZE;
    std::vector<uint64_t> work((size_t)config.nb_blocks * 128);  // 1024 bytes each, aligned for uint64_t
    crypto_argon2(key, KEY_SIZE, work.data(), config, inputs, crypto_argon2_no_extras);
}
inline void make_proof(const uint8_t key[KEY_SIZE], const uint8_t challenge[otp::AUTH_CHALLENGE_SIZE], const uint8_t player_key[otp::AUTH_KEY_SIZE],
                       uint8_t proof[otp::AUTH_PASSWORD_SIZE]) {
    uint8_t message[sizeof DOMAIN_TEXT - 1 + otp::AUTH_CHALLENGE_SIZE + otp::AUTH_KEY_SIZE];
    uint8_t *at = message;
    memcpy(at, DOMAIN_TEXT, sizeof DOMAIN_TEXT - 1);
    at += sizeof DOMAIN_TEXT - 1;
    memcpy(at, challenge, otp::AUTH_CHALLENGE_SIZE);
    at += otp::AUTH_CHALLENGE_SIZE;
    memcpy(at, player_key, otp::AUTH_KEY_SIZE);
    crypto_blake2b_keyed(proof, otp::AUTH_PASSWORD_SIZE, key, KEY_SIZE, message, sizeof message);
}
}  // namespace password
