// Checks for the strings a peer sends that reach game lookups (docs/04 "Input validation", docs/06 section 6): accessory
// entries (ACCESSORIES), AI car definitions (TRAFFIC_CREATE), job tokens (JOB_POST). Shared by the server (refuses the
// packet and counts a strike) and the client core (drops what is bad before the game sees it; a sender cleans its own list
// first, so an honest client never trips the server). Header-only, no std, no Winsock. Every check returns null when the
// input is fine, else a short reason for the log.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "otp.h"

namespace otv {

constexpr int MAX_ENTRY = 223;       // one ACCESSORIES entry: path + fields (senders keep it in 224 bytes with the NUL)
constexpr int MAX_DEF_PATH = 160;    // a /def/....sii path
constexpr int MAX_UNIT_NAME = 95;    // a unit name: cargo (`cargo.meat`), AI car chain (`traffic.magnum`)
constexpr int MAX_UNIT_PARTS = 8;    // dotted tokens in one (seen: 5, `traffic.hoddlen.suv.luxury25.offroad`)
constexpr int MAX_TOKEN = 12;        // SCS token_t: longer names don't fit (the game asserts)
constexpr int MAX_CHAIN = 127;       // TRAFFIC_CREATE chain / trailer chain (the wire allows < 128)
constexpr int MAX_FIELD_KEY = 8, MAX_FIELD_VALUE = 120;
constexpr int MAX_LIST = 128;        // entries in one accessory set (what build_def takes)
constexpr int MAX_PARTS = 32;        // ACCESSORIES parts per set
// Limits of the known fields (docs/04 ACCESSORIES). The cargo ones are the game's enums/counts; real loads are far below them.
constexpr uint32_t MAX_WHEEL_OFFSET = 63, MAX_CARGO_METHOD = 31, MAX_CARGO_MODELS = 64;
constexpr double MAX_HOOK_ANGLE = 360, MAX_CARGO_UNITS = 1000, MAX_CARGO_DIM = 100;

inline bool token_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }
inline bool path_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' || c == '/';
}

// A def file path: "/def/" + A-Z a-z 0-9 _ . - /, no "..", no empty or dot-led segment ("//", "/."), ends in ".sii".
inline const char *def_path(const char *p, size_t len) {
    if (len < 10 || len > MAX_DEF_PATH) return "path length";
    if (memcmp(p, "/def/", 5)) return "not under /def/";
    for (size_t i = 0; i < len; i++) {
        if (!path_char(p[i])) return "character in path";
        if (p[i] == '/' && i + 1 < len && (p[i + 1] == '/' || p[i + 1] == '.')) return "empty or dot segment";
        if (p[i] == '.' && i + 1 < len && p[i + 1] == '.') return "\"..\" in path";
    }
    if (_strnicmp(p + len - 4, ".sii", 4)) return "not a .sii";
    return nullptr;
}

// A unit name: min_parts..MAX_UNIT_PARTS dotted tokens, each 1..12 of a-z 0-9 _.
inline const char *unit_name(const char *s, size_t len, int min_parts) {
    if (!len || len > MAX_UNIT_NAME) return "name length";
    int parts = 1, run = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '.') {
            if (!run) return "empty name part";
            if (++parts > MAX_UNIT_PARTS) return "too many name parts";
            run = 0;
        } else if (!token_char(s[i])) {
            return "character in name";
        } else if (++run > MAX_TOKEN) {
            return "name part over 12 characters";
        }
    }
    if (!run) return "empty name part";
    return parts < min_parts ? "too few name parts" : nullptr;
}

// An AI car's trailer chain (`truck_semi`; empty = none): the game's own set a-z 0-9 . _ space | - (docs/09 "Spawn call"),
// every run of token characters 1..12 long.
inline const char *trailer_chain(const char *s, size_t len) {
    if (len > MAX_CHAIN) return "trailer chain length";
    for (size_t i = 0, run = 0; i < len; i++) {
        char c = s[i];
        if (token_char(c)) {
            if (++run > MAX_TOKEN) return "trailer chain part over 12 characters";
        } else if (c == '.' || c == ' ' || c == '|' || c == '-') {
            run = 0;
        } else {
            return "character in trailer chain";
        }
    }
    return nullptr;
}

// An SCS token value (otp::token): below 38^12 and no empty digit under the top one (token_str would print '?').
inline bool token_ok(uint64_t value) {
    for (int i = 0; value; i++, value /= 38)
        if (i >= MAX_TOKEN || value % 38 == 0) return false;
    return true;
}

// ---- ACCESSORIES entries: "<def path>[;<key>=<value>]..." ----
// Decimal u32 of 1..10 digits, <= max.
inline bool dec_field(const char *s, size_t len, uint32_t max, uint32_t *out = nullptr) {
    if (!len || len > 10) return false;
    uint64_t v = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    if (v > max) return false;
    if (out) *out = (uint32_t)v;
    return true;
}
inline bool hex_field(const char *s, size_t min_len, size_t max_len, size_t len) {
    if (len < min_len || len > max_len) return false;
    for (size_t i = 0; i < len; i++)
        if (!strchr("0123456789abcdefABCDEF", s[i]) || !s[i]) return false;
    return true;
}
// `count` comma-separated finite decimals (as printf %g writes them), each within [lo, hi].
inline bool float_field(const char *s, size_t len, int count, double lo, double hi) {
    size_t at = 0;
    for (int k = 0; k < count; k++) {
        size_t end = at;
        while (end < len && s[end] != ',') end++;
        char num[32];
        if (end == at || end - at >= sizeof num) return false;
        for (size_t i = at; i < end; i++)
            if (!strchr("0123456789.eE+-", s[i]) || !s[i]) return false;
        memcpy(num, s + at, end - at);
        num[end - at] = 0;
        char *stop;
        double v = strtod(num, &stop);
        if (*stop || !isfinite(v) || v < lo || v > hi) return false;
        if (k + 1 < count && end >= len) return false;
        at = end + 1;
    }
    return at == len + 1;  // nothing after the last number
}
// One field (text between ';' and the next ';', without them). `seen`: bit per known key, so a repeat is refused.
inline bool field_ok(const char *f, size_t len, uint32_t *seen) {
    size_t eq = 0;
    while (eq < len && f[eq] != '=') eq++;
    if (!eq || eq > MAX_FIELD_KEY || eq >= len || len - eq - 1 > MAX_FIELD_VALUE) return false;
    for (size_t i = 0; i < eq; i++)
        if (f[i] < 'a' || f[i] > 'z') return false;
    const char *v = f + eq + 1;
    size_t vlen = len - eq - 1;
    for (size_t i = 0; i < vlen; i++)
        if (!(path_char(v[i]) && v[i] != '/') && v[i] != ',' && v[i] != '+') return false;
    if (eq != 1) return true;  // an unknown longer key: receivers ignore it (forward compatible)
    static const char known[] = "opksmhund";
    const char *k = strchr(known, f[0]);
    if (!k) return true;  // an unknown one-letter key, likewise
    uint32_t bit = 1u << (k - known);
    if (*seen & bit) return false;
    *seen |= bit;
    switch (f[0]) {
    case 'o': return dec_field(v, vlen, MAX_WHEEL_OFFSET);
    case 'p': return hex_field(v, 36, 36, vlen);
    case 'k': return vlen > 6 && !memcmp(v, "cargo.", 6) && !unit_name(v, vlen, 2);
    case 's': return hex_field(v, 1, 16, vlen);
    case 'm': {
        size_t a = 0;
        for (int i = 0; i < 3; i++) {
            size_t b = a;
            while (b < vlen && v[b] != ',') b++;
            if (!dec_field(v + a, b - a, MAX_CARGO_METHOD) || (i < 2 && b >= vlen) || (i == 2 && b != vlen)) return false;
            a = b + 1;
        }
        return true;
    }
    case 'h': return float_field(v, vlen, 3, -MAX_HOOK_ANGLE, MAX_HOOK_ANGLE);
    case 'u': return float_field(v, vlen, 1, 0, MAX_CARGO_UNITS);
    case 'n': return dec_field(v, vlen, MAX_CARGO_MODELS);
    case 'd': return float_field(v, vlen, 3, -MAX_CARGO_DIM, MAX_CARGO_DIM);
    }
    return true;
}

// Cleans one entry into `out` (out_size > len): the path must pass (else the entry is dropped: returns why); a malformed field
// is left out (counted in *stripped; e.g. a bad ;k= drops only the load, a bad ;o= lets the receiver number the wheel).
inline const char *clean_entry(const char *in, size_t len, char *out, size_t out_size, int *stripped) {
    *stripped = 0;
    if (!len || len > MAX_ENTRY) return "entry length";
    if (out_size <= len) return "entry length";
    if (memchr(in, 0, len)) return "NUL in entry";
    size_t path_len = 0;
    while (path_len < len && in[path_len] != ';') path_len++;
    if (const char *why = def_path(in, path_len)) return why;
    memcpy(out, in, path_len);
    size_t at = path_len;
    uint32_t seen = 0;
    for (size_t f = path_len; f < len;) {  // in[f] == ';'
        size_t end = f + 1;
        while (end < len && in[end] != ';') end++;
        if (field_ok(in + f + 1, end - f - 1, &seen)) {
            memcpy(out + at, in + f, end - f);
            at += end - f;
        } else {
            (*stripped)++;
        }
        f = end;
    }
    out[at] = 0;
    return nullptr;
}

struct list_report {
    int dropped, stripped;  // entries left out, fields left out
    int first_bad;          // index of the first dropped entry (-1 = none)
    const char *why;        // its reason; or why the whole list was refused
};
// Cleans an assembled list in place (`count` NUL-terminated entries back to back; nothing grows). Returns the entries kept, or
// -1 = refuse the whole list: the first entry (the truck/trailer base) is bad, nothing is left, more than a quarter is bad, or
// it is longer than MAX_LIST. The receiver then shows its default (a clone of its own truck).
inline int clean_list(char *list, int count, list_report *rep) {
    rep->dropped = rep->stripped = 0;
    rep->first_bad = -1;
    rep->why = nullptr;
    if (count > MAX_LIST) {
        rep->why = "too many entries";
        return -1;
    }
    char *read = list, *write = list;
    int kept = 0;
    bool base_bad = false;
    for (int i = 0; i < count; i++) {
        size_t len = strlen(read);
        char clean[MAX_ENTRY + 1];
        int stripped;
        const char *why = clean_entry(read, len, clean, sizeof clean, &stripped);
        read += len + 1;
        if (why) {
            if (!rep->dropped++) rep->first_bad = i, rep->why = why;
            base_bad |= i == 0;
            continue;
        }
        rep->stripped += stripped;
        size_t n = strlen(clean);
        memmove(write, clean, n + 1);  // write <= the entry just read, and n <= its length
        write += n + 1;
        kept++;
    }
    if (base_bad || !kept || rep->dropped * 4 > count) {
        if (!rep->why) rep->why = "empty list";
        return -1;
    }
    return kept;
}

// ---- whole packets (server: refuse on any problem; strict = what a cleaning sender produces) ----
// One ACCESSORIES body: head sane, `count` entries that exactly fill the body, every entry clean (no field stripped).
inline const char *acc_part(const uint8_t *body, int body_len, int *bad_entry) {
    *bad_entry = -1;
    otp::acc_head head;
    if (body_len < (int)sizeof head) return "short";
    memcpy(&head, body, sizeof head);
    if (head.kind >= otp::ACC_KINDS) return "kind";
    if (!head.parts || head.part >= head.parts || head.parts > MAX_PARTS) return "part numbers";
    int at = sizeof head;
    for (int i = 0; i < head.count; i++) {
        if (at >= body_len || at + 1 + body[at] > body_len) return "count/length past the end";
        int len = body[at];
        char clean[MAX_ENTRY + 2];
        int stripped;
        const char *why = clean_entry((const char *)body + at + 1, len, clean, sizeof clean, &stripped);
        if (why || stripped) {
            *bad_entry = i;
            return why ? why : "malformed field";
        }
        at += 1 + len;
    }
    return at == body_len ? nullptr : "bytes after the entries";
}

// One TRAFFIC_CREATE body: car != 0, <= MAX_TRAFFIC_PATHS def paths, then (optional) the spawn spec: chain (empty or a unit
// name), trailer chain, u16 variant, u32 seed; anything after that (the body offset, later additions) is not checked here.
inline const char *traffic_create(const uint8_t *body, int body_len) {
    otp::traffic_create_body create;
    if (body_len < (int)sizeof create) return "short";
    memcpy(&create, body, sizeof create);
    if (!create.car) return "car 0";
    if (create.count > otp::MAX_TRAFFIC_PATHS) return "too many paths";
    int at = sizeof create;
    for (int i = 0; i < create.count; i++) {
        if (at >= body_len || at + 1 + body[at] > body_len) return "path past the end";
        int len = body[at];
        if (const char *why = def_path((const char *)body + at + 1, len)) return why;
        at += 1 + len;
    }
    if (at == body_len) return nullptr;  // no spawn spec (an older owner)
    int chain_len = body[at];
    if (at + 1 + chain_len >= body_len) return "chain past the end";
    if (chain_len > MAX_CHAIN || (chain_len && unit_name((const char *)body + at + 1, chain_len, 2))) return "chain";
    at += 1 + chain_len;
    int trailer_len = body[at];
    if (at + 1 + trailer_len + 6 > body_len) return "trailer chain past the end";
    if (const char *why = trailer_chain((const char *)body + at + 1, trailer_len)) return why;
    return nullptr;
}

}  // namespace otv
