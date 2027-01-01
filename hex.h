// Lowercase hex for keys, key ids and signatures: the client core, the updater (otupd), ot_sign and the server.
// Header-only, CRT only.
#pragma once
#include <ctype.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

namespace hex {

// Two lowercase digits per byte; out holds 2 * len + 1 chars (NUL-terminated).
inline void encode(const uint8_t *data, size_t len, char *out) {
    for (size_t i = 0; i < len; i++) snprintf(out + 2 * i, 3, "%02x", data[i]);
}
// len bytes from 2 * len digits. False at the first character that isn't one, so a text that is too short is never read past its end.
inline bool decode(const char *text, size_t len, uint8_t *out) {
    for (size_t i = 0; i < len; i++) {
        unsigned byte;
        if (!isxdigit((unsigned char)text[2 * i]) || !isxdigit((unsigned char)text[2 * i + 1]) ||
            sscanf(text + 2 * i, "%2x", &byte) != 1)
            return false;
        out[i] = (uint8_t)byte;
    }
    return true;
}

}  // namespace hex
