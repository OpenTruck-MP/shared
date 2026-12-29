// The games opentruck runs on (American Truck Simulator, Euro Truck Simulator 2): everything that differs per game outside
// its code addresses (those are in core/addrmap/). Header-only, shared by the host, the core, the installer and the server.
#pragma once
#include <stdint.h>
#include <string.h>

namespace games {

enum id_t : uint8_t { ATS = 0, ETS2 = 1, COUNT };  // on the wire (otp JOIN / INFO): keep the numbers

struct game_t {
    id_t id;
    const char *key;        // short name: config.ini / server.ini "game", logs, file names
    const char *name;       // "American Truck Simulator"
    const char *short_name; // "ATS"
    const char *exe;        // in bin\win_x64\ (no path)
    const char *steam_dir;  // folder under steamapps\common\ (also the Documents\ folder for logs and profiles)
    const char *sdk_id;     // the SCS SDK's game_id at telemetry init (SCS_GAME_ID_*)
    const char *plate;      // licence plate "text|country" for vehicles we create (a /def/country/<name> of the base game)
    uint32_t steam_app_id;
};

inline const game_t k_games[COUNT] = {
    {ATS, "ats", "American Truck Simulator", "ATS", "amtrucks.exe", "American Truck Simulator", "ats", "OPENTRUCK|california",
     270880},
    {ETS2, "ets2", "Euro Truck Simulator 2", "ETS2", "eurotrucks2.exe", "Euro Truck Simulator 2", "eut2", "OPENTRUCK|germany",
     227300},
};

inline const game_t &get(id_t id) { return k_games[id < COUNT ? id : ATS]; }

inline bool ieq(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y) return false;
    }
    return *a == *b;
}

// By key ("ats", "ets2"), SDK id ("eut2") or short name; null if none matches.
inline const game_t *find(const char *name) {
    if (!name) return nullptr;
    for (const game_t &g : k_games)
        if (ieq(name, g.key) || ieq(name, g.sdk_id) || ieq(name, g.short_name)) return &g;
    return nullptr;
}

// By an executable path or file name (amtrucks.exe / eurotrucks2.exe); null if neither.
inline const game_t *from_exe(const char *path) {
    if (!path) return nullptr;
    const char *file = path;
    for (const char *p = path; *p; p++)
        if (*p == '\\' || *p == '/') file = p + 1;
    for (const game_t &g : k_games)
        if (ieq(file, g.exe)) return &g;
    return nullptr;
}

}  // namespace games

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
namespace games {
// The game this process is (the host and the core run inside it). ATS when the exe is neither, e.g. test tools.
inline const game_t &running() {
    static const game_t *cached;
    if (!cached) {
        char path[MAX_PATH] = {0};
        GetModuleFileNameA(NULL, path, MAX_PATH);
        const game_t *g = from_exe(path);
        cached = g ? g : &k_games[ATS];
    }
    return *cached;
}
}  // namespace games
#endif
