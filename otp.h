// opentruck protocol (OTP) v1: shared by the client core and server/. Spec: PROTOCOL.md.
// UDP, little-endian, packed. Header-only, no Winsock dependency (byte buffers in, byte buffers out).
#pragma once
#include <stdint.h>
#include <string.h>

namespace otp {

constexpr uint16_t MAGIC = 0x544F;  // bytes 'O' 'T'
constexpr uint8_t VERSION = 1;
constexpr uint16_t DEFAULT_PORT = 42870;
constexpr const char *DEFAULT_SERVER = "play.opentruck.xyz";  // client: no `server` line in config.ini
constexpr int MAX_PACKET = 1200;    // never send more (no IP fragmentation)
constexpr int HEADER_SIZE = 12;
// After a secure login (secure.h) every packet ends with u32 counter + u8 tag[16]. A body of MAX_BODY always leaves room for that.
constexpr int SEAL_TAG_SIZE = 16, SEAL_SIZE = 4 + SEAL_TAG_SIZE;
constexpr int MAX_BODY = MAX_PACKET - HEADER_SIZE - SEAL_SIZE;  // 1168
constexpr int MAX_NAME = 32;
constexpr uint32_t TIMEOUT_MS = 5000;  // silence after which a peer is dropped (both directions)
constexpr uint16_t STATE_HZ = 20;      // default STATE rate (20 since 2026-10-16); a server can ask for another (WELCOME, TRAFFIC_OWNER bytes 4..5)
constexpr uint16_t MAX_STATE_HZ = 60;  // one per frame at 60 fps

enum type : uint8_t {
    JOIN = 0x01,           // c->s
    WELCOME = 0x02,        // s->c
    REFUSE = 0x03,         // s->c
    LEAVE = 0x04,          // c->s
    KEEPALIVE = 0x05,      // both
    PLAYER_ADD = 0x06,     // s->c
    PLAYER_REMOVE = 0x07,  // s->c
    INFO_REQ = 0x08,       // anyone->s, no join needed: info_req_body
    INFO = 0x09,           // s->asker: info_body + name
    PING = 0x0A,           // c->s, every 2 s on a server with FT_PING: ping_body
    PONG = 0x0B,           // s->c: u32 time, from that PING
    PINGS = 0x0C,          // s->c, every 2 s to clients that send PING: u8 count + count x ping_entry, everyone who has one
    STATE = 0x10,          // c->s, relayed s->c
    ACCESSORIES = 0x11,    // c->s, relayed s->c (and replayed to late joiners)
    WORLD_TIME = 0x12,     // s->c: the shared time of day (on join + every 5 s); c->s: own clock report (adopted only
                           // while the server has no time yet). world_time_body. docs/08
    WEATHER = 0x13,        // s->c: the server-rolled weather (on join, on change, every 5 s). weather_body, then
                           // weather_sky (newer servers; a client reads only what it knows). docs/08
    PROP_SET = 0x14,       // c->s: create (id 0) or update a world prop; s->c: the server's copy (header.player = owner),
                           // on change, to late joiners and every 5 s. prop_body + path. docs/07
    PROP_REMOVE = 0x15,    // both: prop_remove_body (id 0 = all props)
    PROP_LIST = 0x16,      // s->c: u16 count + u32 ids[count], every 5 s: a client drops server props not in it
    PROP_LAYOUT = 0x17,    // c->s: layout_body + name: save/load/list/delete named prop layouts on the server. docs/07
    SERVER_TEXT = 0x18,    // s->c: u8 len + text (UTF-8, <= 200): a reply for the player's log (layout results, errors)
    // 0x19..0x1f: AI traffic (docs/09, docs/04 "Traffic"). Only the traffic owner's messages are accepted and relayed
    // (--traffic shared: every player's; the non-owners' only to clients with TC_SHARED).
    TRAFFIC_CREATE = 0x19, // owner->s, relayed and cached for late joiners: traffic_create_body + paths; resent every 5 s
    TRAFFIC_STATE = 0x1a,  // owner->s, relayed: traffic_state_head + count x traffic_car (10 Hz, several packets if needed)
    TRAFFIC_REMOVE = 0x1b, // owner->s, relayed: traffic_remove_head + count x u32 car (TR_ALL: every car of this owner)
    TRAFFIC_OWNER = 0x1c,  // s->c: u16 owner player id (0 = none), on join, on change and every 5 s; then (newer servers)
                           // u8 traffic_mode (TM_*): TM_OFF = hold the game's own traffic at 0 while joined (docs/09 §4b);
                           // then (newer servers) u8 remote_mode (RMODE_*): how clients show other players (docs/05 step 5)
                           // then (newer servers) u16 state_hz: how often each client sends its STATE (1..MAX_STATE_HZ)
                           // then (newer servers) u8 traffic_flags (TF_*). c->s (newer clients, every TRAFFIC_OWNER they
                           // get): u8 traffic_caps (TC_*); older servers ignore it
    // --traffic shared only, relayed only to TC_SHARED clients (docs/09 "Handover"):
    TRAFFIC_LANE = 0x1d,   // owner->s, relayed: traffic_lane_head + count x traffic_lane_car (~2 Hz): where each car is on the road
    TRAFFIC_HANDOVER = 0x1e, // traffic_handover_body: s->B offer, B->s done (relayed to TC_SHARED clients, header.player = B) / refused
    TRAFFIC_TRAILERS = 0x1f, // owner->s, relayed to TC_SHARED clients: traffic_trailers_head + per car {u32 car, u8 n, n x traffic_trailer_pose}
    PROP_ACK = 0x20,       // s->c: prop_ack_body: the answer to a create request that had a request id (FT_PROP_ACK). Again for a repeat
    // 0x21..: props
    // 0x30..0x3f: jobs (docs/11 "Server jobs"). The server owns the list; clients put each job into their freight market.
    JOB_POST = 0x30,       // s->c: job_body, on post, to late joiners and every 10 s (clients ignore jobs they already have)
    JOB_LIST = 0x32,       // s->c, with the 10 s repeat: u16 count + count x u32 id: all jobs this player has. A tagged one that's missing in two
                           // lists in a row is gone, its JOB_REMOVE got lost. Not sent with more than MAX_JOB_LIST
    JOB_REMOVE = 0x31,     // s->c: u32 job id (0 = all): stop tagging it (the offer itself stays in the market)
    JOB_REPORT = 0x33,     // c->s: job_report_body: the player's job now, or that they delivered or cancelled one. Only to a server with
                           // FT_JOBS. One at a time, resent until its JOB_REPORT_ACK
    JOB_REPORT_ACK = 0x34, // s->c: u32 seq of a JOB_REPORT
    GPS_SET = 0x35,        // s->c: gps_set_body (a plugin's p:setGps). Sent 3 times, the same seq. Older clients drop it
    // 0x40..0x4f: player keys and roles (docs/04 "Player keys and roles").
    AUTH_CHALLENGE = 0x40, // s->c: u8 challenge[AUTH_CHALLENGE_SIZE], right after WELCOME (and again until AUTH_PROOF arrives). A server
                           // with a password adds u8 salt[AUTH_SALT_SIZE] (password.h; only to clients that sent JF_PASSWORD)
    AUTH_PROOF = 0x41,     // c->s: auth_proof_body: the player's public key + EdDSA signature over auth_message(challenge). When there
                           // was a salt and we have a password: then u8 proof[AUTH_PASSWORD_SIZE] (password.h)
    // The secure login (secure.h), for a JOIN with JF_SECURE. These four are never sealed, except SPLIT.
    SECURE_RETRY = 0x43,   // s->c: u8 cookie[COOKIE_SIZE]: send JOIN again with this in it. Shows that the client is at its address
    SECURE_HELLO = 0x44,   // s->c: secure_hello_body + u8 hello_flags: the server's keys and signature. Again for every repeat of the JOIN
    SECURE_AUTH = 0x45,    // c->s: u8 tag[SEAL_TAG_SIZE] + the encrypted secure_identity. Then WELCOME (or REFUSE), sealed
    SPLIT = 0x46,          // both ways, sealed: split_head + a part of a packet that has no room for its seal
    RECOVERY_SET = 0x47,   // c->s: recovery_set_body (recovery.h): the player's recovery key vouches for the key they logged in with. Only
                           // after a secure login on a server with FT_RECOVERY. Resent until RECOVERY_STATE
    RECOVERY_STATE = 0x48, // s->c: u8 recovery_state, the answer
    DEVICE = 0x49,         // c->s: device_body (device.h): this PC's key. Only after a secure login on a server with FT_DEVICE. Resent until
                           // DEVICE_STATE
    DEVICE_STATE = 0x4A,   // s->c: u8 device_state, the answer. Again when it changes
    PLAYER_ROLE = 0x42,    // s->c: header.player = who; role_body + role name. On join, on change, to late joiners, every 10 s
    // 0x50..0x5f: client management (docs/04 "Client update").
    CLIENT_UPDATE = 0x50,  // s->c (admin `update` command, sent 3x): check the update site now and install what is published,
                           // swapping the core at once (clients with automatic updates off only tell the player). Body: empty, or the build id the admin wants (UTF-8, <= MAX_BUILD_ID,
                           // informational). Clients from before this message ignore it (unknown types are dropped).
    // 0x60..0x6f: text chat (docs/04 "Chat"). Lines starting with '/' are commands, answered with CK_SYSTEM lines.
    CHAT_SEND = 0x60,      // c->s: chat_send_body + text (UTF-8, 1..MAX_CHAT). Resent until CHAT_ACK; the server drops repeats
    CHAT_MSG = 0x61,       // s->c: chat_msg_body + name + role + text. header.player = sender (0 = server/system). Sent twice
    CHAT_ACK = 0x62,       // s->c: u32 cid of a CHAT_SEND the server took (also when it refused it: the reply says why)
    COMMANDS = 0x63,       // s->c: commands_head + count x { u8 len, text[len] }: the /commands this player may use, to fill them in while typing.
                           // "usage\thelp" each, or "<zone>\tname\tname": what fits there. In pages like ZONES. On join, on a change, then
                           // one page every 15 s. Older clients drop it.
    // 0x70..0x7f: server policies a plugin can own (docs/18 "World")
    GHOST = 0x70,          // s->c: ghost_head + count x u16 player ids, on change and every 5 s. owned 0 = the client's own
                           // `rvghost auto` (ghost paused players); 1 = the server decides: a remote is a ghost here while
                           // it is listed or we are, then (client side) until the footprints are clear. Older clients drop it.
    RAYCAST = 0x71,        // s->c: raycast_body: a ground ray straight down where the server can't see (plugins' ot.world.raycast,
                           // sent to the player nearest the spot: only their game has that world loaded). Older clients drop it.
    RAYCAST_HIT = 0x72,    // c->s: raycast_hit_body, the answer (also a miss)
    RAY_ASK = 0x73,        // c->s: raycast_body (req = the client's id): a ground ray where OUR game has no world loaded (a far
                           // `tp` target). The server passes it on as RAYCAST to the player nearest the spot. Older servers drop it.
    RAY_ANSWER = 0x74,     // s->c: raycast_hit_body for a RAY_ASK (req echoed); hit = 0 miss, 1 hit, RAY_FAILED nobody answered
    MAP_STYLE = 0x75,      // s->c: u8 count + count x map_style_entry: players whose map dot isn't the default (a plugin's
                           // p:setMapColor / p:setMapHidden). The whole list, on change, on join and every 5 s; count 0 = all
                           // default. Older clients drop it.
    MAP_SHARE = 0x76,      // c->s, with every TRAFFIC_OWNER the client gets: u8 1 = show me on the public map (opentruck.xyz/map),
                           // 0 = don't. A client that never sent it isn't shown. Older servers ignore it.
    RULES = 0x77,          // s->c: u8 count + count x rule_entry: game settings the server decides. The whole list, on join, on change and
                           // every 5 s. A rule that isn't in it is the player's own setting (again). Skip unknown ones. Older clients drop it.
    MAP_STYLE_MORE = 0x79, // s->c, after MAP_STYLE when it's full: the same, the players that had no room in it
    ZONES = 0x78,          // s->c: zones_head + count x { u8 size, zone_entry, name, corners x { f32 x, f32 z } }: the host's zones, for the maps.
                           // In pages: a list counts once all pages of its version are here. All of them on join and on a change, then
                           // one page now and then. A server that never had a zone sends nothing. Older clients drop it.
    ZONE_LABEL = 0x7A,     // s->c: zone_label_head + text[len]: the label of the zone this player is in, the smallest one with a label. len 0 =
                           // in none. On a change and every 5 s. A server sends nothing until they were in one. Older clients drop it.
    // 0x80..0x8f: client plugins (docs/18 "Client plugins", Plugins-Plan.md phase 2). Only source travels, never bytecode.
    PLUGIN_MANIFEST = 0x80, // s->c: manifest_head + count x { manifest_entry, id, name, version }. On join, on change and
                            // every 5 s. count 0 = the server has none (unload them). Older clients drop it.
    PLUGIN_GET = 0x81,      // c->s: plugin_get_body: send `count` chunks of that bundle starting at `offset`
    PLUGIN_CHUNK = 0x82,    // s->c: plugin_chunk_head + data[len], the answer to PLUGIN_GET
    PLUGIN_MSG = 0x83,      // both ways: a client plugin <-> its own server plugin (ot.net). Body and reliability:
                            // common/plugin_msg.h (u8 id_len, id, u32 stream, u32 mid, u16 len, value). Resent until acked
    PLUGIN_ACK = 0x84,      // both ways: u8 id_len, id, u32 stream, u32 mid of a PLUGIN_MSG the other side took
    // The F2 pages of server plugins (menu_page.h, docs/18 "Menus"). Only with a server that has FT_MENUS
    MENU_MSG = 0x88,        // both ways: the body of a PLUGIN_MSG, the value is a part of a menu_page.h message. Resent until acked
    MENU_ACK = 0x89,        // both ways: the body of a PLUGIN_ACK
    MENU_HELLO = 0x8a,      // c->s: u32 session, random, a new one whenever the client has no pages: it shows them. Every second until the
                            // answer, then every 10 s. s->c: u32 session, u32 epoch
};
#pragma pack(push, 1)
struct zones_head {        // ZONES
    uint32_t version;      // changes with the list
    uint8_t page, pages;   // page 0..pages-1
    uint8_t count;         // zones in this page, 0 only when there are none
};
struct zone_entry {        // `size` in front of it counts everything after itself, so a newer server can put more at the end
    uint8_t flags;         // ZF_*
    uint8_t name_len;      // <= MAX_ZONE_NAME
    uint8_t corners;       // 0 = a circle, else 3..MAX_ZONE_CORNERS, in order
    uint8_t limit_kmh;     // speed limit in it, 20..200, 0 = none. In more than one zone the lowest counts, also against RULE_SPEED_LIMIT
    float x, z, r;         // the circle, or one around all corners
};
struct commands_head {     // COMMANDS
    uint32_t version;      // changes with the list
    uint8_t page, pages;   // page 0..pages-1, 16 pages at most
    uint8_t count;         // lines in this page
};
#pragma pack(pop)
static_assert(sizeof(commands_head) == 7, "commands_head");
constexpr uint8_t ZF_GHOST = 0x01;  // players in it drive through each other
constexpr int MAX_ZONES = 200, MAX_ZONE_NAME = 24, MAX_ZONE_CORNERS = 24;
struct zone_label_head {   // ZONE_LABEL
    uint8_t flags;         // ZF_* of that zone
    uint8_t limit_kmh;     // its speed limit, 0 = none
    uint8_t len;           // <= MAX_ZONE_LABEL bytes of UTF-8 follow
};
constexpr int MAX_ZONE_LABEL = 48;
static_assert(sizeof(zone_entry) + MAX_ZONE_NAME + MAX_ZONE_CORNERS * 8 <= 255, "a zone's size must fit u8");
struct ghost_head {        // GHOST
    uint8_t owned;         // 0 = no server policy (the ids are ignored), 1 = the server's list rules
    uint8_t count;         // <= MAX_GHOSTS player ids follow
};
constexpr int MAX_GHOSTS = 255;
#pragma pack(push, 1)
struct map_style_entry {   // MAP_STYLE: one player's dot on the world map / minimap (client ui/mapdots.cpp)
    uint16_t player;
    uint8_t flags;         // MS_*
    uint8_t rgb[3];        // R, G, B when MS_COLOR
};
#pragma pack(pop)
enum rule_id : uint8_t {
    RULE_FATIGUE = 1,          // 0 off, 1 on: getting tired and mandatory breaks
    RULE_FINES = 2,            // 0 off, 1 on
    RULE_FUEL = 3,             // 0 off, 1 on: fuel is used up
    RULE_SPEED_LIMIT = 4,      // the truck's speed limiter: km/h, 0 = no limiter
    RULE_TRAFFIC_DENSITY = 5,  // the game's own setting for how much AI traffic there is, 0..10
    RULE_ZONE_LIMIT = 6,       // only for this player: the speed limit where they are now, 20..200 km/h (a plugin's zone)
    RULE_GAME_JOBS = 7,        // 0: the game's job lists only show this server's jobs, 1: all of them
};
#pragma pack(push, 1)
struct rule_entry {        // RULES
    uint8_t id;            // rule_id
    uint16_t value;
};
#pragma pack(pop)
constexpr uint8_t MS_HIDDEN = 0x01, MS_COLOR = 0x02;  // hidden: no dot for this player; color: rgb instead of the default blue
constexpr uint32_t MAP_RGB_DEFAULT = 0x2f80ff;      // the blue everyone's dot has without MS_COLOR
constexpr int MAX_MAP_STYLES = (MAX_PACKET - HEADER_SIZE - 1) / (int)sizeof(map_style_entry);  // 197
constexpr int MAX_JOB_LIST = (MAX_BODY - 2) / 4;
constexpr int SEND_MAP_STYLES = (MAX_BODY - 1) / (int)sizeof(map_style_entry);  // 194: what we put into one, see MAX_BODY
constexpr int MAX_CHAT = 200;  // bytes of UTF-8 text in one chat line
constexpr int MAX_BUILD_ID = 95;
// REFUSE body: u8 refuse_reason, then optionally u8 len + text (UTF-8, <= MAX_SERVER_TEXT): the admin's reason for RF_BANNED /
// RF_KICKED, or what to tell them for RF_PASSWORD. PLAYER_REMOVE body: u8 remove_reason, then the same optional u8 len + text for RM_KICKED / RM_BANNED.
// Older readers only look at the first byte.
enum refuse_reason : uint8_t { RF_VERSION = 1, RF_FULL = 2, RF_NAME = 3, RF_BANNED = 4, RF_KICKED = 5 /* rejoin too soon */,
                               RF_GAME = 6 /* the server runs the other game (games.h) */,
                               RF_PASSWORD = 7 /* none sent, wrong, or too many tries; only to clients that sent JF_PASSWORD */ };
enum remove_reason : uint8_t { RM_LEFT = 0, RM_TIMEOUT = 1, RM_REPLACED = 2, RM_SHUTDOWN = 3, RM_KICKED = 4, RM_BANNED = 5 };
constexpr uint32_t KICK_REJOIN_MS = 60000;  // a kicked client's JOINs (same nonce or address) are refused (RF_KICKED) this long
enum state_flags : uint8_t { SF_PAUSED = 1, SF_TRAILER = 2, SF_VALID = 4, SF_EXTRAS = 8, SF_DRIVE = 16,
                             SF_MORE_TRAILERS = 32 /* only with SF_TRAILER: u8 count (1..MAX_MORE_TRAILERS) + trailer_pose each, after everything else */ };
constexpr int MAX_MORE_TRAILERS = 2;  // behind the first: doubles and triples
constexpr int ACC_KINDS = 2 + MAX_MORE_TRAILERS;
enum horn_bits : uint8_t { HB_HORN = 1, HB_AIR_HORN = 2 };

#pragma pack(push, 1)
struct header {
    uint16_t magic;
    uint8_t version, type;
    uint32_t seq;        // per sender, +1 per packet (relayed packets keep the original sender's seq)
    uint16_t player;     // c->s: own id (0 before WELCOME); s->c: the player the message is about
    uint16_t reserved;   // 0
};
struct join_body {       // JOIN, then char name[name_len] (UTF-8, 1..MAX_NAME), then (newer clients) u8 games::id_t; none = ATS,
                         // then (newer clients) u8 join_flags, then with JF_SECURE secure_join
    uint32_t nonce;      // random per client session; a JOIN with a known nonce from a new address keeps the old id
    uint16_t proto;      // = VERSION
    uint8_t name_len;
};
enum join_flags : uint8_t { JF_PASSWORD = 1 /* knows server passwords */, JF_SECURE = 2 /* wants the secure login */,
                            JF_ENCRYPT = 4 /* with JF_SECURE: can encrypt the packets after it */ };
struct welcome_body {    // WELCOME (header.player = your id)
    uint16_t state_hz;
    uint16_t timeout_ms;
    uint8_t max_players;
};                       // then (newer servers) u32 features (FT_*)
enum feature : uint32_t { FT_PROP_ACK = 1, FT_RECOVERY = 2 /* takes RECOVERY_SET */, FT_PING = 4 /* answers PING */,
                          FT_DEVICE = 8 /* takes DEVICE, roles only count on PCs the host allowed */,
                          FT_TRAILERS = 16 /* takes ACCESSORIES of a second and third trailer */,
                          FT_JOBS = 32 /* takes JOB_REPORT */,
                          FT_MENUS = 64 /* takes MENU_HELLO */ };  // what this server can do that older ones can't
struct ping_body {       // PING
    uint32_t time;       // the client's own clock, comes back in PONG
    uint16_t ms;         // what it measured last, NO_PING before the first answer
};
struct ping_entry {      // PINGS
    uint16_t player, ms;
};
constexpr uint16_t NO_PING = 0xffff;
struct info_req_body {   // INFO_REQ
    uint32_t token;      // echoed in INFO (match replies to queries)
};                       // then zeros up to INFO_REQ_SIZE
constexpr int INFO_REQ_SIZE = 240;  // as big as the biggest INFO, so nobody can use a server to make a small packet bigger
struct info_body {       // INFO, then char name[name_len] (UTF-8, 0..MAX_SERVER_NAME), then (newer servers) u8 games::id_t;
                         // none = ATS, then (newer servers) u8 info_flags, u8 server_mode, u8 desc_len, char description[desc_len]
                         // (UTF-8, 0..MAX_DESCRIPTION), then (newer servers) u32 info_more
    uint32_t token;
    uint16_t proto;      // server's protocol version (= VERSION to be joinable)
    uint8_t players, max_players;
    uint8_t name_len;
};
// What the server list shows about a server. The server fills these in from what it really does, so a tag is always true.
enum info_flags : uint8_t {
    IF_PASSWORD = 1,     // needs a password
    IF_ALLOWLIST = 2,    // only players the host added
    IF_TRAFFIC = 4,      // AI traffic (--traffic isn't off)
    IF_PLUGINS = 8,      // sends client plugins, which ask before they run
    // full: the next ones go into info_more
    IF_FATIGUE = 16, IF_FINES = 32, IF_FUEL = 64, IF_SPEED_LIMIT = 128,  // RULES that are on. Not set = off, or up to the player
};
enum info_more : uint32_t {
    IM_SECURE = 1,       // has the secure login
    IM_SECURE_ONLY = 2,  // takes no other (--auth secure)
};
enum server_mode : uint8_t { SM_NONE = 0, SM_FREEROAM = 1, SM_CONVOY = 2, SM_COMPANY = 3, SM_ROLEPLAY = 4 };  // the host's pick (--mode)
constexpr int MAX_SERVER_NAME = 64, MAX_DESCRIPTION = 120;
struct state_body {      // STATE, 73 bytes; + trailer_pose when flags & SF_TRAILER
    uint32_t time_ms;    // sender clock (interpolation timeline)
    uint8_t flags;
    double pos[3];       // world metres (x = sector_x*512 + local x)
    float q[4];          // w, x, y, z
    float vel[3];        // world m/s
    float steer;         // veh+0x690, -1..1
    float speed;         // signed forward m/s
    float rpm;           // 0 = unknown
    uint32_t acc_hash;   // FNV-1a of the current accessory set (see ACCESSORIES)
};
struct trailer_pose {    // 40 bytes
    double pos[3];
    float q[4];
};
struct state_extras {    // 5 bytes, after trailer_pose (if any) when flags & SF_EXTRAS
    uint32_t lights;     // sender's veh+0x2a0 lamp word, raw (blinker lamp bits carry the blink phase; docs/05)
    uint8_t horns;       // horn_bits, held = set
};
struct state_drive {     // 16 bytes, after the extras (if any) when flags & SF_DRIVE (added 2026-10-17; older readers stop before it)
    uint8_t throttle, brake, clutch;  // effective pedals, 0..255 = 0..1
    int8_t gear;         // > 0 forward, < 0 reverse, 0 neutral
    int16_t truck_box[3];    // centimetres along the truck's forward axis from its placement: back, front, then half width.
    int16_t trailer_box[3];  // Same for the trailer (its own placement). All 0 = size unknown. Estimates (docs/18 "Contact")
};
struct acc_head {        // ACCESSORIES, then `count` x { u8 len; char path[len] }
    uint32_t hash;
    uint8_t kind;        // 0 truck, 1 trailer, 2 and 3 the ones behind it (only to a server with FT_TRAILERS, others take it for a broken list)
    uint8_t part, parts; // chunking: part 0..parts-1, each <= MAX_PACKET
    uint8_t count;       // entries in this part
};
struct world_time_body { // WORLD_TIME, 12 bytes
    double day_secs;     // game seconds since midnight, 0..86400 (the day counter stays local to each client)
    float rate;          // game seconds per real second (the game's time scale, core+0x31bc; 3.0 by default)
};
constexpr double DAY_SECS = 86400.0;
struct weather_body {    // WEATHER, 6 bytes
    uint8_t bad;         // the game's weather index: 0 = normal, 1 = bad (rain/snow by climate)
    uint8_t seq;         // +1 per server roll (a client can tell a new roll from a repeat)
    float remaining;     // real seconds until the server's next roll
};
struct weather_sky {     // after weather_body in WEATHER, 5 bytes: the sky variants (clouds/light per sun keyframe, docs/08)
    uint32_t seed;       // seeds the game's sky reroll (per climate: seed ^ fnv1a(climate token)); new with each roll
    uint8_t flag;        // the reroll's day flag (the game takes it from a 32-day table; native convoy sends it too)
};
struct prop_body {       // PROP_SET, 62 bytes, then char path[path_len] (a model .pmd path, 1..MAX_PROP_PATH)
    uint32_t id;         // server-assigned, 1..; 0 in a create request
    double pos[3];       // world metres, like STATE
    float q[4];          // w, x, y, z
    uint64_t look, variant;  // SCS tokens (0 = "default")
    uint8_t flags;       // PF_*; unknown bits are cleared by the server
    uint8_t path_len;
};                       // then prop_attach with PF_ATTACHED, then (c->s, id 0, FT_PROP_ACK) u32 request: any number but 0, the same in
                         // each repeat and new for the next prop. The server makes one prop per number and answers with PROP_ACK
struct prop_ack_body {   // PROP_ACK
    uint32_t request;
    uint32_t id;         // the new prop, 0 = refused
};
enum prop_flags : uint8_t {
    PF_ATTACHED = 1,     // a prop_attach follows the path; pos/q = its last world pose (fallback)
    PF_LIGHT_MASK = 0x0e, PF_LIGHT_SHIFT = 1,  // prop_light: the model's blinking flares (docs/07 "Lights")
    PF_SOLID = 0x10,     // every client gives it a static collider from the model's .pmc (docs/07 "Collision"); not attached ones
};
enum prop_light : uint8_t {  // light mode of a prop; 0 = leave the model alone
    PL_DEFAULT = 0, PL_ON = 1, PL_OFF = 2, PL_HEADLIGHTS = 3, PL_NOT_HEADLIGHTS = 4, PL_BEACONS = 5, PL_NOT_BEACONS = 6,
};
enum prop_part : uint8_t { PP_TRUCK = 1, PP_CABIN = 2, PP_TRAILER = 3 };
struct prop_attach {     // after the path when flags & PF_ATTACHED, 32 bytes. docs/07 "Attachment"
    uint16_t player;     // whose vehicle (must be joined); the server removes the prop when that player leaves
    uint8_t part;        // prop_part: chassis model, cabin model, the trailer's chassis model
    uint8_t pad;
    float off[3];        // in the part model's frame (x right, y up, -z forward), metres, |each| <= MAX_ATTACH_OFF
    float q[4];          // w, x, y, z, in the part's frame
};
constexpr float MAX_ATTACH_OFF = 30.0f;
struct prop_remove_body {
    uint32_t id;         // 0 = all
};
constexpr int MAX_PROP_PATH = 160;
enum layout_op : uint8_t { LO_SAVE = 1, LO_LOAD = 2, LO_LIST = 3, LO_DELETE = 4 };
struct layout_body {     // PROP_LAYOUT, then char name[name_len] (A-Z a-z 0-9 _ -, 1..32; empty for LO_LIST)
    uint8_t op;          // layout_op
    uint8_t name_len;
};
constexpr int MAX_LAYOUT_NAME = 32, MAX_SERVER_TEXT = 200;
// Player keys: EdDSA (Monocypher 4: BLAKE2b-based, not Ed25519) key pair made once per client
// (%LOCALAPPDATA%\opentruck\identity.key). The server sends a random challenge; the client signs AUTH_DOMAIN || challenge. The player's id on every
// server is key_id = first 8 bytes of BLAKE2b-256(public key), shown as 16 hex digits (roles file, bans).
constexpr int AUTH_CHALLENGE_SIZE = 32, AUTH_KEY_SIZE = 32, AUTH_SIG_SIZE = 64;
constexpr int AUTH_SALT_SIZE = 16, AUTH_PASSWORD_SIZE = 32;  // server password: password.h
constexpr char AUTH_DOMAIN[] = "opentruck-auth-v1";  // without the NUL
constexpr int AUTH_MESSAGE_SIZE = (int)sizeof AUTH_DOMAIN - 1 + AUTH_CHALLENGE_SIZE;
// The bytes the player key signs (client) and the server checks the signature against: AUTH_DOMAIN without its NUL, then
// the challenge.
inline void auth_message(const uint8_t challenge[AUTH_CHALLENGE_SIZE], uint8_t out[AUTH_MESSAGE_SIZE]) {
    memcpy(out, AUTH_DOMAIN, sizeof AUTH_DOMAIN - 1);
    memcpy(out + sizeof AUTH_DOMAIN - 1, challenge, AUTH_CHALLENGE_SIZE);
}
struct auth_proof_body {  // AUTH_PROOF
    uint8_t key[AUTH_KEY_SIZE];
    uint8_t sig[AUTH_SIG_SIZE];
};
constexpr int COOKIE_SIZE = 16;
struct secure_join {        // JOIN, after join_flags with JF_SECURE
    uint8_t session_key[32];      // X25519, new for every login
    uint8_t cookie[COOKIE_SIZE];  // from SECURE_RETRY, zeros before that
};
struct secure_hello_body {  // SECURE_HELLO. Newer servers may add to the end, the signature covers that too
    uint8_t sig[AUTH_SIG_SIZE];         // with server_key, over the JOIN and everything after sig (secure.h)
    uint8_t session_key[32];            // X25519, new for every login
    uint8_t server_key[AUTH_KEY_SIZE];  // the server's lasting EdDSA key: clients remember it
    uint8_t password_salt[AUTH_SALT_SIZE];
    uint32_t password_kb;               // Argon2id memory for the password (password.h), 0 = the server has none
    uint8_t password_passes;
};                          // then (newer servers) u8 hello_flags
enum hello_flags : uint8_t { HF_ENCRYPT = 1 /* the packets after this login are encrypted. Only to clients that sent JF_ENCRYPT */ };
struct secure_identity {    // SECURE_AUTH, encrypted
    uint8_t key[AUTH_KEY_SIZE];
    uint8_t sig[AUTH_SIG_SIZE];
    uint8_t password[AUTH_PASSWORD_SIZE];  // password.h, zeros without a password
};
struct recovery_set_body {  // RECOVERY_SET
    uint8_t recovery_key[AUTH_KEY_SIZE];
    uint64_t made;                // unix time. Servers only take a newer one than the last
    uint8_t sig[AUTH_SIG_SIZE];   // with recovery_key, over the player key and made (recovery.h)
};
enum recovery_state : uint8_t { RS_OK = 1 /* this is the player's recovery key here */, RS_OTHER = 2 /* the player has another one here */,
                                RS_MOVED = 3 /* your player key took over that account: join again */,
                                RS_HOST = 4 /* the host has to allow it */, RS_TIME = 5 /* older than the last one, or from the future */ };
struct device_body {        // DEVICE
    uint8_t key[AUTH_KEY_SIZE];   // another one for every server
    uint8_t sig[AUTH_SIG_SIZE];   // over the transcript of the login (device.h)
};
enum device_state : uint8_t { DS_NO_ROLE = 1 /* you have no role here */, DS_OK = 2 /* your role counts on this PC */, DS_WAITING = 3 /* the host has to allow this PC */ };
struct split_head {         // SPLIT, then the bytes of the packet (with its header, without a seal)
    uint32_t id;            // the same in every part, another one for every packet
    uint8_t part, parts;    // part 0..parts-1, parts <= MAX_SPLIT
};
constexpr int MAX_SPLIT = 2;
struct role_body {        // PLAYER_ROLE, then char role[role_len] (UTF-8, 0..MAX_ROLE; empty = plain member, no role tag)
    uint32_t role_rgb;    // 0xRRGGBB, role tag colour
    uint32_t name_rgb;    // 0xRRGGBB name colour, or NAME_RGB_DEFAULT
    uint8_t role_len;
};
constexpr int MAX_ROLE = 24;
constexpr uint32_t NAME_RGB_DEFAULT = 0xffffffffu;
constexpr int MAX_PROPS = 256;  // PROP_LIST must fit one datagram
// AI traffic. `car` is the owner's own id for a car (never the game's traffic id, which the game reuses), 1.., 0 = none.
// TRAFFIC_CREATE, then `count` x { u8 len; char path[len] } (/def/... .sii, the car's accessories), then (newer owners, older
// receivers ignore it) the spawn spec: u8 len + chain (`traffic.magnum`), u8 len + trailer chain, u16 variant, u32 seed (docs/09),
// then (newer owners, once the car's physics actor exists) i16 x 3: the car's +0x28 -> physics actor offset in its own frame, mm
// (receivers put the netobj = actor pose there; docs/09 "Trailers on received cars", 17:55), all 0 = not known yet,
// then (newer owners, trailers with a load) u64: the cargo token the owner's game picked.
struct traffic_create_body {
    uint32_t car;
    uint8_t type;        // the game's traffic type index (veh+0x70), informational
    uint8_t count;       // <= MAX_TRAFFIC_PATHS
};
struct traffic_state_head {   // TRAFFIC_STATE; then the cars, then (newer owners; older readers stop after the cars) u16 the
                              // sender's own AI car count in its game (the --traffic shared spawn tie-break, docs/09)
    uint32_t time_ms;    // owner clock (interpolation timeline)
    uint8_t count;       // traffic_car entries that follow
};
struct traffic_car {          // 30 bytes
    uint32_t car;
    int32_t pos[3];      // world centimetres
    int16_t q[4];        // w, x, y, z, * 32767
    uint16_t speed;      // centimetres per second (0..655 m/s)
    uint32_t lights;     // model+0x1c0 lamp word (docs/09: 0x20 brake, 0x40/0x80 blinkers, 0x03 headlights)
};
enum traffic_remove_flags : uint8_t { TR_ALL = 1 };
enum traffic_mode : uint8_t { TM_LOCAL = 0, TM_OFF = 1 };  // TRAFFIC_OWNER byte 2 (absent = an older server: no opinion)
// TRAFFIC_OWNER byte 6 (absent = an older server): TF_SHARED = --traffic shared: every player sends its own cars (not only the
// owner), and clients use convoy's spawn rule against every remote player (docs/09 "Authority").
// TF_HANDOVER_PAUSE = --handover-pause: a paused player keeps sending its AI cars where they stand, others take them over.
enum traffic_flags : uint8_t { TF_SHARED = 1, TF_HANDOVER_PAUSE = 2 };
// c->s TRAFFIC_OWNER byte 0: TC_SHARED = this client keeps a clock per owner and can draw several owners' cars. The server
// relays the traffic of players other than the owner only to such clients.
// TC_HANDOVER = it adopts cars offered to it and gives its own cars away (TRAFFIC_LANE / TRAFFIC_HANDOVER); the server hands
// a car over only between two such clients (`traffic handover off` clears the bit).
// TC_HANDOVER_PAUSE = it can also give cars away while its game is paused (TF_HANDOVER_PAUSE).
enum traffic_caps : uint8_t { TC_SHARED = 1, TC_HANDOVER = 2, TC_HANDOVER_PAUSE = 4 };
struct traffic_lane_head {    // TRAFFIC_LANE, then `count` x traffic_lane_car
    uint32_t time_ms;    // owner clock, the same one as TRAFFIC_STATE's
    uint8_t count;
};
struct traffic_lane_car {     // 19 bytes: the game's wire lane field (docs/09 "Handover") + the distance along that lane
    uint32_t car;
    uint64_t item;       // road / prefab item uid
    uint16_t lane;       // lane index in the item
    uint8_t kind;        // lane holder kind
    float dist;          // metres along the lane
};
enum traffic_handover_op : uint8_t { TH_OFFER = 0, TH_DONE = 1, TH_REFUSED = 2 };
struct traffic_handover_body {  // 11 bytes. Offer s->B: B, take car `car` of player `from`. Done B->s (relayed with
                                // header.player = B): it is B's car `new_car` now. Refused B->s: it stays with `from`;
                                // s->`from` while it is paused: nobody can take this one, stop sending it
    uint8_t op;          // traffic_handover_op
    uint16_t from;       // the old owner
    uint32_t car;        // its id at the old owner
    uint32_t new_car;    // done: the new owner's id for it; else 0
};
constexpr int MAX_TRAFFIC_LANES = (MAX_PACKET - HEADER_SIZE - 5) / 19;  // 62
constexpr int SEND_TRAFFIC_LANES = (MAX_BODY - 5) / 19;  // 61: what we put into one, see MAX_BODY
struct traffic_trailers_head {  // TRAFFIC_TRAILERS (with every TRAFFIC_STATE, same time_ms), then per car with trailers:
    uint32_t time_ms;           // u32 car, u8 n (1..MAX_TRAFFIC_TRAILERS), n x traffic_trailer_pose (first trailer first)
    uint8_t count;              // cars that follow
};
struct traffic_trailer_pose {   // 20 bytes
    int32_t pos[3];      // world centimetres
    int16_t q[4];        // w, x, y, z * 32767
};
constexpr int MAX_TRAFFIC_TRAILERS = 3;
// TRAFFIC_OWNER byte 3 (absent = an older server): RMODE_CLIENT = each client's config.ini decides, else the server's choice.
enum remote_mode : uint8_t { RMODE_CLIENT = 0, RMODE_CLONE = 1, RMODE_RV = 2 };
struct traffic_remove_head {  // TRAFFIC_REMOVE, then `count` x u32 car
    uint8_t flags;       // traffic_remove_flags
    uint16_t count;
};
constexpr int MAX_TRAFFIC_PATHS = 8, MAX_TRAFFIC_PATH = 160;
constexpr int MAX_TRAFFIC_PER_PACKET = (MAX_PACKET - HEADER_SIZE - 5) / 30;  // 39
constexpr int SEND_TRAFFIC_PER_PACKET = (MAX_BODY - 5) / 30;  // 38
struct raycast_body {     // RAYCAST, 32 bytes
    uint32_t req;          // the server's request id, echoed
    double x, top, z;      // world metres: the ray starts at (x, top, z) and goes straight down
    float len;             // metres (<= MAX_RAY_LEN)
};
struct raycast_hit_body {  // RAYCAST_HIT, 25 bytes
    uint32_t req;
    uint8_t hit;           // 0 = nothing within len (or no physics there), 1 = hit
    double y;              // hit height
    float normal[3];       // hit surface normal (x, y, z)
};
constexpr float MAX_RAY_LEN = 2000.0f;
constexpr uint8_t RAY_FAILED = 2;  // RAY_ANSWER: no player near the spot, or the one asked didn't answer / left
struct job_body {         // JOB_POST, 47 bytes. Names are SCS tokens (see token() below): company.volatile.<co>.<city>
    uint32_t id;           // server job id, 1..
    uint64_t src_company, src_city, dst_company, dst_city, cargo;
    uint16_t hours;        // offer lifetime in game hours, applied when a client puts the job in
    uint8_t urgency;       // job_offer_data urgency 0..2
};                         // then (newer servers) u32: what the server pays on top, 0 = nothing
enum job_report_kind : uint8_t { JR_NONE = 0 /* no job now */, JR_ACTIVE = 1 /* on this one */, JR_DELIVERED = 2, JR_CANCELLED = 3 };
struct job_report_body {  // JOB_REPORT, 62 bytes
    uint32_t seq;         // goes up by one, starts from the clock
    uint8_t kind;         // job_report_kind
    uint64_t src_company, src_city, dst_company, dst_city, cargo;  // tokens like in job_body, 0 with JR_NONE
    float km;             // JR_ACTIVE: planned, JR_DELIVERED: driven
    int64_t money;        // the game's own: JR_ACTIVE what it will pay, JR_DELIVERED what it paid, JR_CANCELLED the penalty
    float damage;         // JR_DELIVERED: the cargo's, 0..1
    uint8_t loaded;       // JR_ACTIVE: 1 = the cargo is on the trailer
};
struct gps_set_body {     // GPS_SET, 21 bytes
    uint32_t seq;         // other than the last one = new
    uint8_t on;           // 1 = route to x/z, 0 = clear the route
    double x, z;
};
static_assert(sizeof(job_report_body) == 62 && sizeof(gps_set_body) == 21, "packed");
struct chat_send_body {    // CHAT_SEND, then char text[len]
    uint32_t cid;          // the sender's own line id, increasing (seeded from its clock, so it keeps rising across core reloads)
    uint8_t len;           // 1..MAX_CHAT
};
enum chat_kind : uint8_t {
    CK_PLAYER = 0,         // a player's line to everyone
    CK_SERVER = 1,         // the host's announcement (server `say`)
    CK_SYSTEM = 2,         // a reply to one player only (command output, "muted", "too fast")
    CK_PRIVATE = 3,        // /msg: to one player (and echoed to the sender); `to` = the recipient
};
struct chat_msg_body {     // CHAT_MSG, then char name[name_len], role[role_len], text[text_len]
    uint32_t mid;          // server line id, +1 per line (receivers drop a repeat)
    uint8_t kind;          // chat_kind
    uint16_t to;           // CK_PRIVATE: the recipient's id; else 0
    uint32_t role_rgb;     // 0xRRGGBB (PLAYER_ROLE colours at the time of sending)
    uint32_t name_rgb;     // 0xRRGGBB or NAME_RGB_DEFAULT
    uint8_t name_len;      // sender's name (0..MAX_NAME; empty for server/system lines)
    uint8_t role_len;      // sender's role (0..MAX_ROLE; empty = plain member)
    uint8_t text_len;      // 1..MAX_CHAT
};
// Client plugins. A bundle is a plugin's client/ and shared/ files (IDE stubs left out) as one blob:
//   "OTPB" u8 BUNDLE_VERSION u16 count, then count x { u16 path_len; char path[path_len]; u32 size; u8 data[size] }
// sorted by path ("client/main.luau", "shared/consts.luau"). Its sha256 names it in the manifest and the client's cache.
struct manifest_head {     // PLUGIN_MANIFEST
    uint32_t serial;       // +1 whenever the server rebuilds its bundles (informational)
    uint8_t count;         // <= MAX_CLIENT_PLUGINS entries follow
};
struct manifest_entry {    // then char id[id_len], name[name_len], version[version_len]
    uint8_t sha256[32];    // of the bundle
    uint32_t size;         // bundle bytes (<= MAX_BUNDLE)
    uint16_t perms;        // plugin_perm bits from plugin.toml `permissions`
    uint8_t id_len, name_len, version_len;  // <= MAX_PLUGIN_ID, MAX_PLUGIN_NAME, MAX_PLUGIN_VERSION
};
struct plugin_get_body {   // PLUGIN_GET
    uint8_t sha256[32];
    uint32_t offset;       // a multiple of PLUGIN_CHUNK_DATA
    uint8_t count;         // 1..MAX_GET_CHUNKS
};
struct plugin_chunk_head { // PLUGIN_CHUNK, then data[len]
    uint8_t sha256[32];
    uint32_t offset, total;
    uint16_t len;          // PLUGIN_CHUNK_DATA, less for the last chunk
};
enum plugin_perm : uint16_t {  // what a client plugin may touch; the client only builds the API parts that were granted
    PP_UI = 1, PP_NAMETAGS = 2, PP_TELEMETRY = 4, PP_WORLD = 8, PP_INPUT = 16, PP_NET = 32, PP_STORAGE = 64, PP_CAMERA = 128,
    PP_FATIGUE = 256
};
inline const char *const PLUGIN_PERM_NAMES[] = {"ui", "nametags", "telemetry", "world", "input", "net", "storage", "camera", "fatigue"};  // bit order
constexpr int PLUGIN_PERM_COUNT = 9;
constexpr int MAX_CLIENT_PLUGINS = 8, MAX_PLUGIN_ID = 32, MAX_PLUGIN_NAME = 48, MAX_PLUGIN_VERSION = 16;
constexpr uint32_t MAX_BUNDLE = 1u << 20;
constexpr int PLUGIN_CHUNK_DATA = 1024, MAX_GET_CHUNKS = 16;
constexpr uint8_t BUNDLE_VERSION = 1;
#pragma pack(pop)
static_assert(sizeof(manifest_head) == 5, "manifest_head");
static_assert(sizeof(manifest_entry) == 41, "manifest_entry");
static_assert(sizeof(plugin_get_body) == 37, "plugin_get_body");
static_assert(sizeof(plugin_chunk_head) == 42, "plugin_chunk_head");
static_assert(sizeof(manifest_head) + MAX_CLIENT_PLUGINS * (sizeof(manifest_entry) + MAX_PLUGIN_ID + MAX_PLUGIN_NAME +
              MAX_PLUGIN_VERSION) <= MAX_PACKET - HEADER_SIZE, "PLUGIN_MANIFEST must fit one datagram");
static_assert(sizeof(plugin_chunk_head) + PLUGIN_CHUNK_DATA <= MAX_PACKET - HEADER_SIZE, "PLUGIN_CHUNK must fit one datagram");
static_assert(sizeof(chat_send_body) == 5, "chat_send_body");
static_assert(sizeof(chat_msg_body) == 18, "chat_msg_body");
static_assert(sizeof(job_body) == 47, "job_body");
static_assert(sizeof(auth_proof_body) == 96, "auth_proof_body");
static_assert(sizeof(secure_join) == 48, "secure_join");
static_assert(sizeof(secure_hello_body) == 149, "secure_hello_body");
static_assert(sizeof(secure_identity) == 128, "secure_identity");
static_assert(sizeof(recovery_set_body) == 104, "recovery_set_body");
static_assert(sizeof(device_body) == 96, "device_body");
static_assert(sizeof(split_head) == 6, "split_head");
static_assert(sizeof(role_body) == 9, "role_body");
static_assert(sizeof(traffic_create_body) == 6, "traffic_create_body");
static_assert(sizeof(traffic_state_head) == 5, "traffic_state_head");
static_assert(sizeof(traffic_car) == 30, "traffic_car");
static_assert(sizeof(traffic_remove_head) == 3, "traffic_remove_head");
static_assert(sizeof(traffic_lane_head) == 5, "traffic_lane_head");
static_assert(sizeof(traffic_lane_car) == 19, "traffic_lane_car");
static_assert(sizeof(traffic_handover_body) == 11, "traffic_handover_body");
static_assert(sizeof(traffic_trailers_head) == 5, "traffic_trailers_head");
static_assert(sizeof(traffic_trailer_pose) == 20, "traffic_trailer_pose");
static_assert(sizeof(prop_body) == 62, "prop_body");
static_assert(sizeof(prop_ack_body) == 8, "prop_ack_body");
static_assert(sizeof(header) == 12, "header");
static_assert(sizeof(world_time_body) == 12, "world_time_body");
static_assert(sizeof(weather_body) == 6, "weather_body");
static_assert(sizeof(weather_sky) == 5, "weather_sky");
static_assert(sizeof(join_body) == 7, "join_body");
static_assert(sizeof(welcome_body) == 5, "welcome_body");
static_assert(sizeof(state_body) == 73, "state_body");
static_assert(sizeof(info_body) == 9, "info_body");
static_assert(sizeof(trailer_pose) == 40, "trailer_pose");
static_assert(sizeof(state_extras) == 5, "state_extras");
static_assert(sizeof(acc_head) == 8, "acc_head");
static_assert(sizeof(state_drive) == 16, "state_drive");
static_assert(sizeof(prop_attach) == 32, "prop_attach");
static_assert(sizeof(prop_remove_body) == 4, "prop_remove_body");
static_assert(sizeof(layout_body) == 2, "layout_body");
static_assert(sizeof(ping_body) == 6, "ping_body");
static_assert(sizeof(ping_entry) == 4, "ping_entry");
static_assert(1 + 255 * sizeof(ping_entry) <= MAX_BODY, "PINGS with everyone");
static_assert(sizeof(info_req_body) == 4, "info_req_body");
static_assert(sizeof(raycast_body) == 32, "raycast_body");
static_assert(sizeof(raycast_hit_body) == 25, "raycast_hit_body");
static_assert(sizeof(map_style_entry) == 6, "map_style_entry");
static_assert(sizeof(rule_entry) == 3, "rule_entry");
static_assert(sizeof(ghost_head) == 2, "ghost_head");
static_assert(MAX_MAP_STYLES == 197, "MAX_MAP_STYLES");

inline int write_header(uint8_t *packet, uint8_t type, uint32_t seq, uint16_t player) {
    header head = {MAGIC, VERSION, type, seq, player, 0};
    memcpy(packet, &head, sizeof head);
    return HEADER_SIZE;
}
// Returns false for anything that isn't an OTP v1 packet.
inline bool read_header(const uint8_t *packet, int len, header *out) {
    if (len < HEADER_SIZE) return false;
    memcpy(out, packet, sizeof *out);
    return out->magic == MAGIC && out->version == VERSION;
}
constexpr uint32_t FNV1A_BASIS = 2166136261u;  // FNV-1a offset basis: the hash of nothing; chain calls by passing the last hash
inline uint32_t fnv1a(const void *data, size_t len, uint32_t hash = FNV1A_BASIS) {
    for (size_t i = 0; i < len; i++) hash = (hash ^ ((const uint8_t *)data)[i]) * 16777619u;
    return hash;
}
// SCS token_t: up to 12 chars of 0-9 a-z _ (A-Z folds to a-z), value = sum c_i * 38^i with 0-9 -> 1..10, a-z -> 11..36,
// _ -> 37. 0 = invalid. docs/11 "Job info".
inline uint64_t token(const char *text) {
    uint64_t value = 0, place = 1;
    for (int i = 0; text[i]; i++) {
        char c = text[i];
        int digit;
        if (c >= '0' && c <= '9') digit = c - '0' + 1;
        else if (c >= 'a' && c <= 'z') digit = c - 'a' + 11;
        else if (c >= 'A' && c <= 'Z') digit = c - 'A' + 11;
        else if (c == '_') digit = 37;
        else return 0;
        if (i >= 12) return 0;
        value += (uint64_t)digit * place;
        place *= 38;
    }
    return value;
}
// Like token() but case-sensitive: only 0-9 a-z _ (A-Z is invalid). Command arguments for model looks and road events.
inline bool token_exact(const char *text, uint64_t *out) {
    static const char alphabet[] = "0123456789abcdefghijklmnopqrstuvwxyz_";
    uint64_t value = 0, place = 1;
    for (int i = 0; text[i]; i++) {
        const char *c = strchr(alphabet, text[i]);
        if (!c || !*c || i >= 12) return false;
        value += (uint64_t)(c - alphabet + 1) * place;
        place *= 38;
    }
    *out = value;
    return value != 0;
}
inline const char *token_str(uint64_t value, char out[13]) {
    static const char alphabet[] = "0123456789abcdefghijklmnopqrstuvwxyz_";
    int len = 0;
    while (value && len < 12) {
        int digit = (int)(value % 38);
        out[len++] = digit ? alphabet[digit - 1] : '?';
        value /= 38;
    }
    out[len] = 0;
    return out;
}

// a - b for wrapping u32 sequence numbers
inline int32_t seq_diff(uint32_t a, uint32_t b) { return (int32_t)(a - b); }

}  // namespace otp
