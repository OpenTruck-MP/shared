// Device keys (PROTOCOL.md "Device key"), the same code on both sides. Needs monocypher.
//
// A second key pair that never leaves the PC, next to the player key that people can copy. A host can ask for it before somebody gets
// the powers of their role. It signs the login it was used in, so nobody can use the message anywhere else.
#pragma once
#include <stdint.h>
#include <string.h>

#include "monocypher.h"
#include "otp.h"

namespace device {

constexpr char SIGNS[] = "opentruck-device-v1";
constexpr char KEY_SEED[] = "opentruck-device-key-v1";

inline void statement(const uint8_t both[64], uint8_t out[sizeof SIGNS + 64]) {
    memcpy(out, SIGNS, sizeof SIGNS);  // with its NUL
    memcpy(out + sizeof SIGNS, both, 64);
}
// both: the transcript of the secure login. Each server gets another key, so they can't compare who has which PC.
inline void prove(const uint8_t secret[32], const uint8_t server_key[32], const uint8_t both[64], otp::device_body *out) {
    uint8_t text[sizeof KEY_SEED + 32], seed[32], secret_key[64], signed_text[sizeof SIGNS + 64];
    memcpy(text, KEY_SEED, sizeof KEY_SEED);
    memcpy(text + sizeof KEY_SEED, server_key, 32);
    crypto_blake2b_keyed(seed, sizeof seed, secret, 32, text, sizeof text);
    crypto_eddsa_key_pair(secret_key, out->key, seed);  // wipes seed
    statement(both, signed_text);
    crypto_eddsa_sign(out->sig, secret_key, signed_text, sizeof signed_text);
    crypto_wipe(secret_key, sizeof secret_key);
}
inline bool good(const otp::device_body &body, const uint8_t both[64]) {
    uint8_t text[sizeof SIGNS + 64];
    statement(both, text);
    return crypto_eddsa_check(body.sig, body.key, text, sizeof text) == 0;
}

}  // namespace device
