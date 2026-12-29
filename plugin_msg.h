// PLUGIN_MSG / PLUGIN_ACK (otp.h 0x83/0x84, docs/18 "Plugin messages"): a client plugin and its own server plugin exchange
// Luau values. Shared by the client core (core/plugins/api_net.cpp) and the server (server/src/plugins/api_net.cpp), so the
// codec and the resend rules are the same on both ends. Header-only; needs Luau's lua.h (both builds have it).
//
// Body:  u8 id_len, char id[id_len], u32 stream, u32 mid, u16 len, u8 value[len]      (ACK: the same up to mid)
// Value: u8 tag: 0 nil | 1 false | 2 true | 3 f64 | 4 str (u16 len, bytes) | 5 array (u16 n, n values)
//              | 6 map (u16 n, n x {u8 key_len, key, value})
// Limits: value <= MAX_VALUE bytes (one datagram), depth <= MAX_DEPTH, <= MAX_ENTRIES values in all, map keys are strings
// of 1..MAX_KEY bytes, no NaN / inf. A decoder treats every byte as hostile.
//
// Delivery (link below): reliable and in order per plugin and peer. Each message is resent every RESEND s until acked
// (WINDOW in flight, QUEUE waiting), given up after GIVE_UP s. `stream` is random per sender session, so a receiver can
// tell a new session (core reload, server restart) from an old one: a new stream starts again at mid 1. A gap that a
// given-up message left is skipped after GAP_SKIP s. Sends are rate limited (RATE per s, BURST), and so are receives.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "lua.h"

namespace plugin_msg {
constexpr size_t MAX_VALUE = 1000, MAX_KEY = 64, MAX_ID = 32;
constexpr int MAX_DEPTH = 8, MAX_ENTRIES = 256;
constexpr size_t WINDOW = 8, QUEUE = 32, HOLD = 32;
constexpr double RESEND = 0.3, GIVE_UP = 5, GAP_SKIP = 6;
constexpr double RATE = 20, BURST = 40;
enum tag : uint8_t { T_NIL, T_FALSE, T_TRUE, T_NUM, T_STR, T_ARRAY, T_MAP };

// ---- value codec ----
namespace detail {
inline void put16(std::string &out, size_t v) {
    out += (char)(v & 0xff);
    out += (char)(v >> 8);
}
inline const char *encode(lua_State *L, int idx, std::string &out, int depth, int &entries) {
    if (++entries > MAX_ENTRIES) return "too many values (256 at most)";
    if (out.size() > MAX_VALUE) return "too big (1000 bytes at most)";
    switch (lua_type(L, idx)) {
    case LUA_TNIL: out += (char)T_NIL; return nullptr;
    case LUA_TBOOLEAN: out += (char)(lua_toboolean(L, idx) ? T_TRUE : T_FALSE); return nullptr;
    case LUA_TNUMBER: {
        double v = lua_tonumber(L, idx);
        if (!isfinite(v)) return "numbers must be finite";
        out += (char)T_NUM;
        out.append((const char *)&v, 8);
        return nullptr;
    }
    case LUA_TSTRING: {
        size_t len;
        const char *s = lua_tolstring(L, idx, &len);
        if (len > MAX_VALUE) return "too big (1000 bytes at most)";
        out += (char)T_STR;
        put16(out, len);
        out.append(s, len);
        return nullptr;
    }
    case LUA_TTABLE: break;
    default: return "only nil, booleans, numbers, strings and tables can be sent";
    }
    if (depth >= MAX_DEPTH) return "tables nested too deep (8 at most)";
    if (!lua_checkstack(L, 4)) return "out of stack";
    idx = lua_absindex(L, idx);
    int keys = 0, strings = 0;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        lua_pop(L, 1);
        keys++;
        if (lua_type(L, -1) == LUA_TSTRING) strings++;
        if (keys > MAX_ENTRIES) {
            lua_pop(L, 1);
            return "too many values (256 at most)";
        }
    }
    int n = lua_objlen(L, idx);
    if (keys == n) {  // 1..n (lua_objlen = a border; with exactly n keys they are 1..n)
        out += (char)T_ARRAY;
        put16(out, n);
        for (int i = 1; i <= n; i++) {
            lua_rawgeti(L, idx, i);
            const char *err = encode(L, -1, out, depth + 1, entries);
            lua_pop(L, 1);
            if (err) return err;
        }
        return nullptr;
    }
    if (strings != keys) return "a table must be an array (1..n) or have only string keys";
    out += (char)T_MAP;
    put16(out, keys);
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        size_t len;
        const char *key = lua_tolstring(L, -2, &len);
        if (len == 0 || len > MAX_KEY) {
            lua_pop(L, 2);
            return "map keys must be 1..64 bytes";
        }
        out += (char)len;
        out.append(key, len);
        const char *err = encode(L, -1, out, depth + 1, entries);
        lua_pop(L, 1);
        if (err) {
            lua_pop(L, 1);
            return err;
        }
    }
    return nullptr;
}
struct reader {
    const uint8_t *p, *end;
    int entries = 0;
    bool get(void *dst, size_t n) {
        if ((size_t)(end - p) < n) return false;
        memcpy(dst, p, n);
        p += n;
        return true;
    }
    bool u16(uint16_t *v) { return get(v, 2); }
};
inline bool decode(lua_State *L, reader &r, int depth) {
    uint8_t t;
    if (++r.entries > MAX_ENTRIES || !r.get(&t, 1) || !lua_checkstack(L, 3)) return false;
    switch (t) {
    case T_NIL: lua_pushnil(L); return true;
    case T_FALSE: lua_pushboolean(L, 0); return true;
    case T_TRUE: lua_pushboolean(L, 1); return true;
    case T_NUM: {
        double v;
        if (!r.get(&v, 8) || !isfinite(v)) return false;
        lua_pushnumber(L, v);
        return true;
    }
    case T_STR: {
        uint16_t len;
        if (!r.u16(&len) || (size_t)(r.end - r.p) < len) return false;
        lua_pushlstring(L, (const char *)r.p, len);
        r.p += len;
        return true;
    }
    case T_ARRAY:
    case T_MAP: {
        uint16_t n;
        if (depth >= MAX_DEPTH || !r.u16(&n) || n > MAX_ENTRIES || n > (size_t)(r.end - r.p)) return false;
        lua_createtable(L, t == T_ARRAY ? n : 0, t == T_MAP ? n : 0);
        for (int i = 1; i <= n; i++) {
            if (t == T_MAP) {
                uint8_t len;
                if (!r.get(&len, 1) || len == 0 || len > MAX_KEY || (size_t)(r.end - r.p) < len) return false;
                lua_pushlstring(L, (const char *)r.p, len);
                r.p += len;
            }
            if (!decode(L, r, depth + 1)) return false;
            if (t == T_MAP) lua_rawset(L, -3);
            else lua_rawseti(L, -2, i);
        }
        return true;
    }
    }
    return false;
}
}  // namespace detail

// The value at idx -> bytes. nullptr = ok, else why not (for the plugin: "too big ...").
inline const char *encode(lua_State *L, int idx, std::string *out) {
    out->clear();
    int entries = 0;
    int top = lua_gettop(L);
    const char *err = detail::encode(L, idx, *out, 0, entries);
    lua_settop(L, top);
    if (!err && out->size() > MAX_VALUE) err = "too big (1000 bytes at most)";
    return err;
}
// Bytes -> one value pushed on L. False (nothing pushed) for anything malformed or over a limit, or trailing bytes.
inline bool decode(lua_State *L, const uint8_t *data, size_t len) {
    if (len > MAX_VALUE) return false;
    int top = lua_gettop(L);
    detail::reader r{data, data + len};
    if (detail::decode(L, r, 0) && r.p == r.end) return true;
    lua_settop(L, top);
    return false;
}

// ---- bodies ----
inline bool id_ok(const char *id, size_t len) {
    if (len == 0 || len > MAX_ID) return false;
    for (size_t i = 0; i < len; i++) {
        char ch = id[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) return false;
    }
    return true;
}
struct parsed {
    std::string id;
    uint32_t stream = 0, mid = 0;
    const uint8_t *value = nullptr;
    uint16_t len = 0;
};
// PLUGIN_MSG (with_value) or PLUGIN_ACK body -> out. Returns the body length (0 = didn't fit `cap`).
inline int write_body(uint8_t *out, size_t cap, const std::string &id, uint32_t stream, uint32_t mid, const std::string *value) {
    size_t need = 1 + id.size() + 8 + (value ? 2 + value->size() : 0);
    if (need > cap || id.size() > MAX_ID || (value && value->size() > MAX_VALUE)) return 0;
    uint8_t *p = out;
    *p++ = (uint8_t)id.size();
    memcpy(p, id.data(), id.size());
    p += id.size();
    memcpy(p, &stream, 4);
    memcpy(p + 4, &mid, 4);
    p += 8;
    if (value) {
        uint16_t len = (uint16_t)value->size();
        memcpy(p, &len, 2);
        memcpy(p + 2, value->data(), len);
        p += 2 + len;
    }
    return (int)(p - out);
}
inline bool read_body(const uint8_t *body, int body_len, bool with_value, parsed *out) {
    if (body_len < 1) return false;
    size_t id_len = body[0];
    if ((size_t)body_len < 1 + id_len + 8 || !id_ok((const char *)body + 1, id_len)) return false;
    out->id.assign((const char *)body + 1, id_len);
    const uint8_t *p = body + 1 + id_len;
    memcpy(&out->stream, p, 4);
    memcpy(&out->mid, p + 4, 4);
    p += 8;
    size_t left = body_len - (p - body);
    if (!with_value) return left == 0 && out->mid != 0;
    if (left < 2) return false;
    memcpy(&out->len, p, 2);
    out->value = p + 2;
    return left == 2u + out->len && out->len <= MAX_VALUE && out->mid != 0;
}

// ---- delivery ----
struct bucket {  // token bucket: RATE per second, BURST deep
    double tokens = BURST, at = 0;
    bool take(double now) {
        if (at) tokens = fmin(BURST, tokens + (now - at) * RATE);
        at = now;
        if (tokens < 1) return false;
        tokens -= 1;
        return true;
    }
};
// One plugin with one peer, both directions. Times in seconds (any monotonic clock).
struct link {
    struct pending {
        uint32_t mid;
        std::string value;
        double first = -1, next = 0;  // first = when it went out the first time (-1 = not yet)
    };
    uint32_t out_stream = 0, next_mid = 1;
    std::deque<pending> out;
    bucket send_rate, receive_rate;
    uint32_t in_stream = 0, in_next = 1;
    bool in_known = false;
    std::map<uint32_t, std::string> held;  // arrived ahead of in_next
    double gap_since = 0;
    uint32_t given_up = 0;

    // nullptr = queued; else why not ("rate limit", "queue full").
    const char *queue(std::string &&value, double now) {
        if (out.size() >= QUEUE) return "queue full (32 unacknowledged messages)";
        if (!send_rate.take(now)) return "rate limit (20 per second)";
        out.push_back({next_mid++, std::move(value)});
        return nullptr;
    }
    // send(mid, value) for every message due (new, or not acked within RESEND); drops those older than GIVE_UP.
    template <class Send> void pump(double now, Send send) {
        for (size_t i = 0; i < out.size() && i < WINDOW;) {
            pending &m = out[i];
            if (m.first >= 0 && now - m.first > GIVE_UP) {
                out.erase(out.begin() + i);
                given_up++;
                continue;
            }
            if (m.first < 0 || now >= m.next) {
                if (m.first < 0) m.first = now;
                m.next = now + RESEND;
                send(m.mid, m.value);
            }
            i++;
        }
    }
    void acked(uint32_t stream, uint32_t mid) {
        if (stream != out_stream) return;
        for (size_t i = 0; i < out.size(); i++)
            if (out[i].mid == mid) {
                out.erase(out.begin() + i);
                return;
            }
    }
    // A PLUGIN_MSG arrived. Returns true when the sender should get an ACK (taken, or a repeat of one already taken).
    // deliver(value) runs for each message that is next in order (maybe several, maybe none).
    template <class Deliver> bool received(uint32_t stream, uint32_t mid, const uint8_t *value, size_t len, double now,
                                           Deliver deliver) {
        if (!in_known || stream != in_stream) {  // a new session of the sender
            in_known = true;
            in_stream = stream;
            in_next = 1;
            held.clear();
            gap_since = 0;
        }
        if (mid < in_next) return true;  // a repeat: our ACK was lost
        if (mid - in_next >= HOLD) return false;
        if (!held.count(mid)) {
            if (!receive_rate.take(now)) return false;  // flood: no ACK, the sender may try again later
            held[mid].assign((const char *)value, len);
        }
        flush(deliver);
        gap_since = held.empty() ? 0 : gap_since ? gap_since : now;
        return true;
    }
    // Skip a gap left by a message the sender gave up on.
    template <class Deliver> void check_gap(double now, Deliver deliver) {
        if (held.empty() || !gap_since || now - gap_since < GAP_SKIP) return;
        in_next = held.begin()->first;
        flush(deliver);
        gap_since = held.empty() ? 0 : now;
    }
    template <class Deliver> void flush(Deliver deliver) {
        for (auto it = held.find(in_next); it != held.end(); it = held.find(in_next)) {
            std::string value = std::move(it->second);
            held.erase(it);
            in_next++;
            deliver(value);
        }
    }
};
}  // namespace plugin_msg
