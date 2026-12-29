// The client plugin API as data (docs/18 "Client plugins"): one table that both sides read, so the docs can't drift.
//   - the client core (core/plugins/api.cpp) binds every entry to its C function by name, and only builds the entries whose
//     permission the plugin has (and the player accepted);
//   - the server's `--api-stub` (server/src/plugins/typings.cpp) writes opentruck_client.luau from it for plugin authors.
// Header-only, no dependencies. Add a function here and its binding in api.cpp together (the client logs any entry without one).
#pragma once
#include <stdint.h>

namespace plugin_client {
constexpr int API_VERSION = 1;  // = the server's plugin API version (plugin.toml `api`)

struct type_doc {
    const char *name, *type, *doc;
};
struct fn_doc {
    const char *table;  // "" = the opentruck module itself, else ot.<table>
    const char *name, *type, *doc;
    uint16_t perm;      // otp::plugin_perm bit needed, 0 = always there
};
struct event_doc {
    const char *name, *handler, *doc;
    uint16_t perm;
};
struct table_doc {
    const char *name, *doc;
    uint16_t perm;
};

// Permission bits (same values as otp::plugin_perm; repeated so this header stays standalone).
constexpr uint16_t P_ALWAYS = 0, P_UI = 1, P_TELEMETRY = 4, P_WORLD = 8, P_INPUT = 16, P_NET = 32, P_CAMERA = 128, P_FATIGUE = 256;

inline const type_doc TYPES[] = {
    {"Kind", "\"info\" | \"good\" | \"warn\" | \"bad\"", "Colour of a toast or banner."},
    {"ToastOptions", "{ seconds: number?, kind: Kind? }", "seconds: 1..30 (default 5), kind: default \"info\"."},
    {"Me", "{ id: number, name: string, ghost: boolean, ghostWhy: string?, paused: boolean, x: number, y: number, z: number, speed: number, "
           "throttle: number, brake: number, clutch: number, gear: number, rpm: number }",
     "The local player. ghost = other players drive through us; ghostWhy says why (\"server\", \"paused\", \"clearing\": "
     "still overlapping someone after a ghost ended). speed in m/s. id 0 while not joined. throttle/brake/clutch 0..1 "
     "(effective: cruise control counts), gear > 0 forward, < 0 reverse, 0 neutral; all 0 with an opentruck.dll older than "
     "2026-10-17."},
    {"Vec3", "{ x: number, y: number, z: number }", "A world position or direction (game metres; y is up)."},
    {"Pose", "{ x: number, y: number, z: number, heading: number, pitch: number?, roll: number? }",
     "A world placement. Angles in degrees: heading counter-clockwise seen from above (0 = facing -z), then pitch (nose "
     "up), then roll (right side down): the same as ot.props on the server, so a pose can be sent there as it is."},
    {"Hit", "{ x: number, y: number, z: number, normal: Vec3, distance: number }",
     "Where a ray hit the world (roads, terrain, buildings, static props; never vehicles or plugin previews)."},
    {"Camera", "{ x: number, y: number, z: number, heading: number, pitch: number }", "The game camera: position and view angles (degrees)."},
    {"PreviewOptions",
     "{ anchor: (\"aim\" | \"fixed\")?, pose: Pose?, heading: number?, lift: number?, right: number?, ahead: number?, "
     "ground: (\"tilt\" | \"upright\" | \"none\")?, look: string?, variant: string? }",
     "anchor \"aim\" (default): follows ot.world.aim() every frame; \"fixed\": stays at `pose`. heading (degrees, default 0) "
     "turns it; right/ahead (metres, in its heading frame) and lift (up) shift it. ground: \"tilt\" (default) rests it on "
     "the ground under it like `model level` (height and tilt), \"upright\" only the height, \"none\" leaves y as the "
     "anchor's. look/variant: model tokens (default \"default\"; only read when the model loads)."},
    {"Key",
     "\"Q\" | \"E\" | \"R\" | \"F\" | \"G\" | \"T\" | \"X\" | \"Z\" | \"C\" | \"V\" | \"1\" | \"2\" | \"3\" | \"4\" | "
     "\"5\" | \"6\" | \"7\" | \"8\" | \"9\" | \"Enter\" | \"Space\" | \"Tab\" | \"Backspace\" | \"Delete\" | \"Up\" | "
     "\"Down\" | \"Left\" | \"Right\" | \"PageUp\" | \"PageDown\" | \"Home\" | \"End\" | \"WheelUp\" | \"WheelDown\" | "
     "\"MouseLeft\" | \"MouseRight\"",
     "The keys a plugin can see, only while it holds the input (ot.input.capture). Esc and F2 are never given out: they "
     "always end a capture."},
    {"Mods", "{ shift: boolean, ctrl: boolean, alt: boolean }", "Modifier keys held with a key event."},
    {"CameraMode",
     "\"interior\" | \"chase\" | \"top\" | \"roof\" | \"leanout\" | \"bumper\" | \"wheel\" | \"cinematic\" | \"debug\" | "
     "\"wander\" | \"other\"",
     "A game camera. The first 8 are the ones the camera keys pick (default keys 1-8 in this order). \"debug\" is the "
     "developer free camera, \"wander\" the game's idle camera, \"other\" anything else (only ever reported)."},
    {"CaptureEnd", "\"esc\" | \"f2\" | \"plugin\" | \"paused\" | \"left\" | \"refused\"",
     "Why a capture ended: the player pressed Esc or F2, the plugin released it, the game paused, we left the server, or "
     "the overlay didn't take it (no UI host)."},
    {"SleepLevel", "\"rested\" | \"tiredSoon\" | \"tired\" | \"off\"",
     "The game's own sleep warnings: \"tiredSoon\" past 85% of the awake limit (\"you are getting tired\"), \"tired\" past "
     "120% (\"you are tired\", the screen starts to blink). \"off\" = fatigue simulation is off in the Gameplay settings."},
    {"BreakLevel", "\"ok\" | \"soon\" | \"overdue\" | \"off\"",
     "The mandatory break: \"soon\" = 120 game minutes or less left (the game's warning), \"overdue\" = past it. \"off\" = "
     "mandatory break simulation is off in the Gameplay settings."},
    {"Fatigue",
     "{ awake: number, limit: number, sleep: SleepLevel, sinceBreak: number, breakLeft: number, onBreak: number, "
     "brk: BreakLevel, held: number? }",
     "The local driver's timers, in game minutes. awake / limit = how tired (limit is 840 = 14 h on a default profile; it "
     "is also the time allowed between mandatory breaks). breakLeft = limit - sinceBreak, negative when overdue. onBreak = "
     "time spent on the current break. held = both counters are pinned there (`fatigue hold` / config.ini fatigue_hold): "
     "set() is undone within a second."},
};

inline const table_doc TABLES[] = {
    {"ui", "On-screen UI in our overlay (permission \"ui\"). Declarative only: no raw draw calls.", P_UI},
    {"world", "The game world around the player: aim rays and a local preview model (permission \"world\").", P_WORLD},
    {"input", "Keys while the plugin holds the input, like chat does (permission \"input\").", P_INPUT},
    {"net", "Messages with this plugin's own server part (permission \"net\").", P_NET},
    {"camera", "Which game camera the player sees, and keeping them in some (permission \"camera\").", P_CAMERA},
    {"fatigue", "The driver's sleep and mandatory break timers (read: permission \"telemetry\" or \"fatigue\"; change: \"fatigue\").",
     P_TELEMETRY | P_FATIGUE},
};

inline const fn_doc FUNCTIONS[] = {
    {"", "log", "(...any) -> ()", "Write a line to opentruck.log, tagged with the plugin id.", P_ALWAYS},
    {"", "now", "() -> number", "Seconds since the core started (monotonic).", P_ALWAYS},
    {"", "after", "(seconds: number, fn: () -> ()) -> number", "Run fn once after `seconds`. Returns a timer id.", P_ALWAYS},
    {"", "every", "(seconds: number, fn: () -> ()) -> number", "Run fn every `seconds` (>= 0.05). Returns a timer id.", P_ALWAYS},
    {"", "cancel", "(id: number) -> ()", "Stop a timer from after/every.", P_ALWAYS},
    {"", "has", "(permission: string) -> boolean", "Whether this plugin got a permission (\"ui\", \"telemetry\", ...).", P_ALWAYS},
    {"", "me", "() -> Me", "The local player's state.", P_TELEMETRY},
    {"ui", "toast", "(text: string, options: ToastOptions?) -> ()",
     "Show a short message near the top of the screen. At most 4 at once; more wait their turn.", P_UI},
    {"ui", "banner", "(key: string, text: string?, kind: Kind?) -> ()",
     "A line that stays on the HUD until removed: set it with text, remove it with nil. Up to 4 per plugin, by key.", P_UI},
    {"world", "aim", "(maxDistance: number?) -> Hit?",
     "A ray from the camera through the mouse cursor while this plugin holds the input, else through the screen centre. "
     "Up to maxDistance metres (default 300, at most 1000). nil = nothing hit.", P_WORLD},
    {"world", "camera", "() -> Camera?", "The game camera now; nil while there is none (menus, loading).", P_WORLD},
    {"world", "preview", "(model: string, options: PreviewOptions?) -> (boolean, string?)",
     "Show (or replace) this plugin's preview: a model only this player sees, never sent to the server, that rays and "
     "trucks pass through. model = a catalog name, token or /path.pmd, like `model spawn`. One per plugin; it goes when "
     "the plugin stops. Returns true and the model's game path (/model/...pmd: what ot.props.spawn on the server needs), "
     "or false and why for a model that isn't there.", P_WORLD},
    {"world", "previewSet", "(options: PreviewOptions) -> boolean",
     "Change the preview's options (only the fields given; the model stays). false without a preview.", P_WORLD},
    {"world", "previewPose", "() -> Pose?", "Where the preview is this frame (after ground snapping): the pose to commit. nil without one.", P_WORLD},
    {"world", "previewGround", "(upright: boolean?) -> Pose?",
     "Rest the preview on the ground under it once (height and tilt, or only height with upright = true) and switch it "
     "to anchor \"fixed\" there. Returns the new pose, nil without a preview or when no ground is under it.", P_WORLD},
    {"world", "previewClear", "() -> ()", "Remove the preview.", P_WORLD},
    {"input", "capture", "(on: boolean, label: string?) -> (boolean, string?)",
     "Take the keyboard and mouse like chat does (the game gets no input; the cursor shows) and show `label` in a strip "
     "at the top. Keys arrive in ot.onKey. Esc and F2 always end it for the player. false + why when not possible (not "
     "joined, paused, the F2 menu or chat is open, another plugin holds it). capture(false) gives it back.", P_INPUT},
    {"input", "capturing", "() -> boolean", "Whether this plugin holds the input now.", P_INPUT},
    {"input", "down", "(key: Key) -> boolean", "Whether the key is held now (false when not capturing).", P_INPUT},
    {"net", "send", "(msg: any) -> (boolean, string?)",
     "Send a value to this plugin's server part (its ot.onClientMessage). msg: nil, boolean, number, string or a table of "
     "those (an array, or string keys), at most 1000 bytes encoded, 8 levels, 256 values. Reliable and in order; false + "
     "why when it can't be queued (too big, 20 per second, 32 waiting, not joined).", P_NET},
    {"camera", "get", "() -> CameraMode?", "The camera now; nil while there is none (menus, loading).", P_CAMERA},
    {"camera", "force", "(mode: CameraMode?) -> (boolean, string?)",
     "Switch to `mode` and keep the player there: their own switches are undone (a frame of the other view may show). "
     "Only the 8 driving cameras. nil releases it. With several plugins forcing, the latest call wins until it releases. "
     "false + why for a mode that isn't allowed (allow) or unknown. Not applied while the game is paused.", P_CAMERA},
    {"camera", "allow", "(modes: { CameraMode }?) -> (boolean, string?)",
     "Only let the player use these cameras: switching to another one goes back to the last allowed one (or the first "
     "listed). nil allows all again. Plugins' lists combine (a camera must be in every list); false + why when that "
     "would leave none, or a forced camera isn't in it. E.g. allow({\"interior\"}) = first person only; debug and "
     "wander are blocked unless listed.", P_CAMERA},
    {"fatigue", "get", "() -> Fatigue?", "The timers now; nil while no profile is loaded.", P_TELEMETRY | P_FATIGUE},
    {"fatigue", "set", "(values: { awake: number?, sinceBreak: number? }) -> (boolean, string?)",
     "Set either counter (game minutes, 0..10000; 0 = fully rested / break just taken). Only the fields given change. "
     "false + why with no profile loaded.", P_FATIGUE},
    {"fatigue", "reset", "() -> boolean", "Rested and break taken: both counters to 0. false with no profile loaded.", P_FATIGUE},
};

inline const event_doc EVENTS[] = {
    {"onLoad", "() -> ()", "After the main chunk ran.", P_ALWAYS},
    {"onUnload", "() -> ()", "Before the plugin stops (left the server, the server changed it, the core reloads).", P_ALWAYS},
    {"onTick", "(dt: number) -> ()", "About 10 times a second; dt = seconds since the last one.", P_ALWAYS},
    {"onGhostChange", "(ghost: boolean, why: string?) -> ()",
     "We became a ghost or solid again. Same meaning as ot.me().ghost / ghostWhy.", P_TELEMETRY},
    {"onKey", "(key: Key, down: boolean, mods: Mods) -> ()",
     "A key went down or up while this plugin holds the input. WheelUp/WheelDown only come as down.", P_INPUT},
    {"onCaptureEnd", "(why: CaptureEnd) -> ()", "This plugin's capture ended (also after capture(false)).", P_INPUT},
    {"onMessage", "(msg: any) -> ()", "This plugin's server part sent ot.net.send(p, msg) to us.", P_NET},
    {"onCameraSwitch", "(mode: CameraMode, previous: CameraMode, byPlugin: boolean) -> ()",
     "The camera changed (by the player, or byPlugin = a force / allow of any plugin put it there).", P_CAMERA},
    {"onFatigueChange", "(state: Fatigue, changed: \"sleep\" | \"brk\") -> ()",
     "state.sleep or state.brk moved to another level (checked once a second; also after a set, a sleep or a profile load). "
     "Not at the start: read ot.fatigue.get() in onLoad.", P_TELEMETRY | P_FATIGUE},
};
}  // namespace plugin_client
