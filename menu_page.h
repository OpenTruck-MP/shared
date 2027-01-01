// The F2 pages of server plugins (MENU_* in otp.h, docs/18 "Menus"): what a page is, its bytes, and how a page that doesn't fit in one
// packet is cut up. Shared by the server (server/src/plugins/api_menu.cpp) and the client (core/net/server_menu.cpp). No Lua, no game.
// A reader treats every byte as hostile: counts, lengths, numbers and text are checked, and a page is taken whole or not at all.
//
// Both ways: MENU_MSG / MENU_ACK have the bodies and the resend rules of PLUGIN_MSG / PLUGIN_ACK (plugin_msg.h), one link per plugin. Each
// value is a part: part_head + data. The parts of one message put together:
//   s->c  u8 MM_SHOW, u32 epoch, u32 version, page   | u8 MM_HIDE, u32 epoch | u8 MM_OPEN, u32 epoch
//   c->s  u8 MM_EVENT, u32 version, event
// epoch: the server's number for this session of the client. A client that sees a new one drops the pages it has.
// Text is u16 length + UTF-8.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <deque>
#include <string>
#include <vector>

namespace menu_page {
constexpr size_t MAX_PAGE = 24000, MAX_EVENT = 8000, PART = 900;  // bytes
constexpr size_t MAX_ITEMS = 100, MAX_OPTIONS = 600;              // options and rows: of the whole page
constexpr size_t MAX_ID = 64, MAX_TITLE = 32, MAX_LABEL = 120, MAX_TEXT = 1000, MAX_INPUT_TEXT = 300;
constexpr double MAX_NUMBER = 1e12;

enum message : uint8_t { MM_SHOW = 1, MM_HIDE, MM_OPEN, MM_EVENT };
enum item_type : uint8_t { TEXT, BUTTON, INPUT, NUMBER, SELECT, TOGGLE, LIST, LINE, TYPE_COUNT };
enum item_flags : uint8_t { IF_LIVE = 1, IF_DISABLED = 2, IF_SAME_LINE = 4, IF_SEARCH = 8, IF_ALL = 15 };
enum item_style : uint8_t { ST_PLAIN, ST_TITLE, ST_DIM, ST_GOOD, ST_BAD, ST_WARN, ST_ACCENT, STYLE_COUNT };
enum event_kind : uint8_t { CLICK, CHANGE };

struct option {  // of a SELECT, or a row of a LIST
    std::string id, text, detail, button;  // detail, button: rows only
    bool disabled = false;
};
struct item {
    item_type type = TEXT;
    uint8_t flags = 0, style = ST_PLAIN;
    std::string id, text, value, hint;       // value: INPUT its text, SELECT the chosen option's id
    double number = 0, lo = -MAX_NUMBER, hi = MAX_NUMBER, step = 1;  // NUMBER; TOGGLE: number 0 or 1
    uint16_t max = 100;                      // INPUT, bytes
    std::vector<option> options;
    bool has_value() const { return type == INPUT || type == NUMBER || type == SELECT || type == TOGGLE; }
};
struct page {
    std::string title;
    bool reset = false;  // the player's input goes: every field shows the value from here
    std::vector<item> items;
    const item *find(const std::string &id) const {
        for (auto &i : items)
            if (!i.id.empty() && i.id == id) return &i;
        return nullptr;
    }
};
struct field {
    std::string id, text;  // text: INPUT, SELECT
    double number = 0;     // NUMBER, TOGGLE
};
struct event {
    event_kind kind = CLICK;
    std::string id, row;
    std::vector<field> fields;
};

// Valid UTF-8 without control characters (a line break is fine where lines are).
inline bool text_ok(const std::string &s, size_t max, bool lines = false) {
    if (s.size() > max) return false;
    for (size_t i = 0; i < s.size();) {
        uint8_t c = (uint8_t)s[i];
        if (c < 0x80) {
            if (c == 0x7f || (c < 0x20 && !(lines && c == '\n'))) return false;
            i++;
            continue;
        }
        int more = c >= 0xc2 && c <= 0xdf ? 1 : (c & 0xf0) == 0xe0 ? 2 : c >= 0xf0 && c <= 0xf4 ? 3 : 0;
        if (!more || i + more >= s.size() + 0u) return false;
        uint32_t code = c & (0x3f >> more);
        for (int k = 1; k <= more; k++) {
            uint8_t next = (uint8_t)s[i + k];
            if ((next & 0xc0) != 0x80) return false;
            code = code << 6 | (next & 0x3f);
        }
        if ((more == 2 && code < 0x800) || (more == 3 && code < 0x10000) || code > 0x10ffff || (code >= 0xd800 && code < 0xe000) || (code >= 0x80 && code < 0xa0)) return false;
        i += more + 1;
    }
    return true;
}
inline bool number_ok(double v) { return v >= -MAX_NUMBER && v <= MAX_NUMBER; }  // false for NaN

// nullptr = fine, else what's wrong. The writer's check (the plugin gets the text) and the reader's.
inline const char *check(const item &i) {
    if (i.type >= TYPE_COUNT || i.style >= STYLE_COUNT || (i.flags & ~IF_ALL)) return "unknown type, style or flag";
    bool named = i.has_value() || i.type == BUTTON || i.type == LIST;
    if (named && i.id.empty()) return "needs an id";
    if (!text_ok(i.id, MAX_ID)) return "id: 64 bytes of text at most";
    if (!text_ok(i.text, i.type == TEXT ? MAX_TEXT : MAX_LABEL, i.type == TEXT)) return i.type == TEXT ? "text: 1000 bytes at most" : "text or label: one line of 120 bytes at most";
    if (!text_ok(i.hint, MAX_LABEL)) return "hint: one line of 120 bytes at most";
    if (!number_ok(i.number) || !number_ok(i.lo) || !number_ok(i.hi) || !number_ok(i.step) || i.lo > i.hi || i.step < 0) return "value, min, max or step is not a usable number";
    if (i.max < 1 || i.max > MAX_INPUT_TEXT) return "max: 1 to 300";
    if (!text_ok(i.value, i.type == INPUT ? i.max : MAX_ID)) return "value: too long, or not text";
    if (i.type != SELECT && i.type != LIST && !i.options.empty()) return "only a select has options, and only a list has rows";
    for (size_t k = 0; k < i.options.size(); k++) {
        const option &o = i.options[k];
        if (o.id.empty() || !text_ok(o.id, MAX_ID)) return "an option or row needs an id of 64 bytes at most";
        if (!text_ok(o.text, MAX_LABEL) || !text_ok(o.detail, MAX_LABEL) || !text_ok(o.button, MAX_TITLE)) return "an option or row: one line of 120 bytes at most, its button 32";
    }
    return nullptr;
}
inline const char *check(const page &p) {
    if (p.title.empty() || !text_ok(p.title, MAX_TITLE)) return "title: 1 to 32 bytes";
    if (p.items.size() > MAX_ITEMS) return "too many items (100 at most)";
    size_t options = 0;
    for (size_t i = 0; i < p.items.size(); i++) {
        options += p.items[i].options.size();
        for (size_t k = 0; k < i; k++)
            if (!p.items[i].id.empty() && p.items[k].id == p.items[i].id) return "two items have the same id";
    }
    return options > MAX_OPTIONS ? "too many options and rows (600 at most in one page)" : nullptr;
}

// ---- bytes ----
struct writer {
    std::string out;
    void raw(const void *data, size_t size) { out.append((const char *)data, size); }
    void u8(uint8_t v) { raw(&v, 1); }
    void u16(size_t v) { uint16_t n = (uint16_t)v; raw(&n, 2); }
    void u32(uint32_t v) { raw(&v, 4); }
    void f64(double v) { raw(&v, 8); }
    void text(const std::string &s) { u16(s.size()); out += s; }
};
struct reader {
    const uint8_t *p, *end;
    bool ok = true;
    reader(const void *data, size_t size) : p((const uint8_t *)data), end(p + size) {}
    void raw(void *to, size_t size) {
        if (!ok || (size_t)(end - p) < size) {
            ok = false;
            memset(to, 0, size);
            return;
        }
        memcpy(to, p, size);
        p += size;
    }
    uint8_t u8() { uint8_t v; raw(&v, 1); return v; }
    uint16_t u16() { uint16_t v; raw(&v, 2); return v; }
    uint32_t u32() { uint32_t v; raw(&v, 4); return v; }
    double f64() { double v; raw(&v, 8); return v; }
    std::string text() {
        size_t size = u16();
        if (!ok || (size_t)(end - p) < size) {
            ok = false;
            return "";
        }
        std::string s((const char *)p, size);
        p += size;
        return s;
    }
    bool done() const { return ok && p == end; }
};

inline void write(writer &w, const page &p) {
    w.text(p.title);
    w.u8(p.reset);
    w.u16(p.items.size());
    for (const item &i : p.items) {
        w.u8(i.type), w.u8(i.flags), w.u8(i.style);
        w.text(i.id), w.text(i.text);
        if (i.type == INPUT || i.type == SELECT) w.text(i.value);
        if (i.type == INPUT || i.type == SELECT || i.type == LIST) w.text(i.hint);
        if (i.type == INPUT) w.u16(i.max);
        if (i.type == NUMBER || i.type == TOGGLE) w.f64(i.number);
        if (i.type == NUMBER) w.f64(i.lo), w.f64(i.hi), w.f64(i.step);
        if (i.type != SELECT && i.type != LIST) continue;
        w.u16(i.options.size());
        for (const option &o : i.options) {
            w.text(o.id), w.text(o.text);
            if (i.type == LIST) w.text(o.detail), w.text(o.button), w.u8(o.disabled);
        }
    }
}
inline bool read(reader &r, page *p) {
    *p = page();
    p->title = r.text();
    p->reset = r.u8() != 0;
    size_t count = r.u16(), options = 0;
    if (count > MAX_ITEMS) return false;
    for (size_t n = 0; n < count && r.ok; n++) {
        item i;
        uint8_t type = r.u8();
        if (type >= TYPE_COUNT) return false;
        i.type = (item_type)type;
        i.flags = r.u8(), i.style = r.u8();
        i.id = r.text(), i.text = r.text();
        if (i.type == INPUT || i.type == SELECT) i.value = r.text();
        if (i.type == INPUT || i.type == SELECT || i.type == LIST) i.hint = r.text();
        if (i.type == INPUT) i.max = r.u16();
        if (i.type == NUMBER || i.type == TOGGLE) i.number = r.f64();
        if (i.type == NUMBER) i.lo = r.f64(), i.hi = r.f64(), i.step = r.f64();
        if (i.type == SELECT || i.type == LIST) {
            size_t many = r.u16();
            if ((options += many) > MAX_OPTIONS) return false;
            for (size_t k = 0; k < many && r.ok; k++) {
                option o;
                o.id = r.text(), o.text = r.text();
                if (i.type == LIST) o.detail = r.text(), o.button = r.text(), o.disabled = r.u8() != 0;
                i.options.push_back(std::move(o));
            }
        }
        if (!r.ok || check(i)) return false;
        p->items.push_back(std::move(i));
    }
    return r.done() && !check(*p);
}
inline void write(writer &w, const event &e) {
    w.u8(e.kind), w.text(e.id), w.text(e.row);
    w.u16(e.fields.size());
    for (const field &f : e.fields) w.text(f.id), w.text(f.text), w.f64(f.number);
}
inline bool read(reader &r, event *e) {
    *e = event();
    uint8_t kind = r.u8();
    if (kind > CHANGE) return false;
    e->kind = (event_kind)kind;
    e->id = r.text(), e->row = r.text();
    size_t count = r.u16();
    if (count > MAX_ITEMS) return false;
    for (size_t n = 0; n < count && r.ok; n++) {
        field f;
        f.id = r.text(), f.text = r.text(), f.number = r.f64();
        if (!text_ok(f.id, MAX_ID) || !text_ok(f.text, MAX_INPUT_TEXT) || !number_ok(f.number)) return false;
        e->fields.push_back(std::move(f));
    }
    return r.done() && text_ok(e->id, MAX_ID) && text_ok(e->row, MAX_ID);
}
// An event against the page the player has: true = that button is there and they may press it. Its fields become exactly the page's, in
// its order, with a value that the page allows; a SELECT whose choice is gone is "".
inline bool settle(const page &p, event *e) {
    const item *what = p.find(e->id);
    if (!what || (what->flags & IF_DISABLED)) return false;
    if (e->kind == CHANGE && (!what->has_value() || !(what->flags & IF_LIVE))) return false;
    if (e->kind == CLICK && what->type != BUTTON && what->type != LIST) return false;
    if (what->type == LIST) {
        bool there = false;
        for (const option &o : what->options) there |= o.id == e->row && !o.button.empty() && !o.disabled;
        if (!there) return false;
    } else e->row.clear();
    std::vector<field> fields;
    for (const item &i : p.items) {
        if (!i.has_value()) continue;
        field f = {i.id, i.value, i.number};
        if (!(i.flags & IF_DISABLED))
            for (const field &given : e->fields)
                if (given.id == i.id) f.text = given.text, f.number = given.number;
        if (i.type == INPUT && !text_ok(f.text, i.max)) f.text = i.value;
        if (i.type == NUMBER) f.number = f.number < i.lo ? i.lo : f.number > i.hi ? i.hi : f.number;
        if (i.type == TOGGLE) f.number = f.number != 0;
        if (i.type == SELECT) {
            bool there = false;
            for (const option &o : i.options) there |= o.id == f.text;
            if (!there) f.text.clear();
        }
        fields.push_back(std::move(f));
    }
    e->fields = std::move(fields);
    return true;
}

// ---- parts ----
#pragma pack(push, 1)
struct part_head {
    uint16_t message, index;  // message: +1 each
    uint8_t last;
};
#pragma pack(pop)
struct sender {
    std::deque<std::string> waiting;
    size_t at = 0;  // of the first one
    uint16_t message = 0, index = 0;
    // put(part) -> false when it can't take more now
    template <class Put> void pump(Put put) {
        while (!waiting.empty()) {
            const std::string &now = waiting.front();
            size_t size = now.size() - at < PART ? now.size() - at : PART;
            part_head head = {message, index, (uint8_t)(at + size == now.size())};
            std::string part((const char *)&head, sizeof head);
            part.append(now, at, size);
            if (!put(std::move(part))) return;
            at += size, index++;
            if (head.last) waiting.pop_front(), at = 0, index = 0, message++;
        }
    }
    bool started() const { return at != 0; }
};
struct receiver {
    std::string data;
    uint16_t message = 0, index = 0;
    bool open = false;
    // True when `part` was the last one: `data` is the message. A message with a part missing is dropped.
    bool take(const uint8_t *part, size_t size, size_t max) {
        part_head head;
        if (size < sizeof head) return false;
        memcpy(&head, part, sizeof head);
        if (head.index == 0) data.clear(), message = head.message, index = 0, open = true;
        if (!open || head.message != message || head.index != index || data.size() + size - sizeof head > max) return open = false;
        data.append((const char *)part + sizeof head, size - sizeof head);
        index++;
        if (head.last) open = false;
        return head.last != 0;
    }
};
}  // namespace menu_page
