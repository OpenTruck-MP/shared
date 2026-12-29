#!/usr/bin/env bash
# The server's third-party sources into third_party/ (gitignored) of the repo this one is a submodule of, the same
# tags and layout as tools/fetch_monocypher.ps1 and tools/fetch_luau.ps1 on Windows: monocypher, luau (VM + compiler)
# and LuaBridge3 (with its Luau destructor patch).
# Each is skipped when its VERSION.txt already has the tag. Run by the server's tools/linux/server.sh build. Needs curl, tar, python3.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
if [ ! -f "$ROOT/CMakeLists.txt" ]; then
    echo "run this from the shared/ folder inside a client or server checkout" >&2
    exit 1
fi
TP="$ROOT/third_party"
MONOCYPHER_TAG=4.0.2
LUAU_TAG=0.740
BRIDGE_TAG=3.0-rc12

# fetch <name> <tag> <url>: unpack the archive's top folder into $SRC (a temp dir), or return 1 when already present
fetch() {
    local name=$1 tag=$2 url=$3
    if [ "$(cat "$TP/$name/VERSION.txt" 2>/dev/null | tr -d '\r\n ')" = "$tag" ]; then
        echo "$name $tag already present"
        return 1
    fi
    TMP="$(mktemp -d)"
    # set -e is off inside a function called from `if`, so fail explicitly
    curl -fsSL "$url" | tar -xz -C "$TMP" || { echo "fetch_deps: download of $name $tag failed ($url)" >&2; exit 1; }
    SRC="$(find "$TMP" -mindepth 1 -maxdepth 1 -type d | head -n 1)"
    rm -rf "${TP:?}/$name"
    mkdir -p "$TP/$name"
}
done_fetch() {
    local name=$1 tag=$2
    cp "$SRC"/LICEN* "$TP/$name/" 2>/dev/null || true
    echo "$tag" > "$TP/$name/VERSION.txt"
    rm -rf "$TMP"
    echo "$name $tag installed"
}

if fetch monocypher "$MONOCYPHER_TAG" "https://github.com/LoupVaillant/Monocypher/archive/refs/tags/$MONOCYPHER_TAG.tar.gz"; then
    cp "$SRC/src/monocypher.c" "$SRC/src/monocypher.h" "$TP/monocypher/"
    done_fetch monocypher "$MONOCYPHER_TAG"
fi

if fetch luau "$LUAU_TAG" "https://github.com/luau-lang/luau/archive/refs/tags/$LUAU_TAG.tar.gz"; then
    for dir in Common Ast Bytecode Compiler VM; do cp -r "$SRC/$dir" "$TP/luau/$dir"; done
    done_fetch luau "$LUAU_TAG"
fi

if fetch luabridge3 "$BRIDGE_TAG" "https://github.com/kunitoki/LuaBridge3/archive/refs/tags/$BRIDGE_TAG.tar.gz"; then
    cp -r "$SRC/Source/LuaBridge" "$TP/luabridge3/LuaBridge"
    # Luau's lua_newuserdatadtor destructor takes (lua_State*, void*); LuaBridge3 passes a (void*) lambda.
    python3 - "$TP/luabridge3/LuaBridge/detail/LuaHelpers.h" <<'EOF'
import sys
path = sys.argv[1]
text = open(path, encoding='utf-8').read()
patched = text.replace('lua_newuserdatadtor(L, sz, [](void* x)', 'lua_newuserdatadtor(L, sz, [](lua_State*, void* x)').replace(
    'lua_newuserdatadtor(L, maximum_space_needed_to_align<U>(), [](void* x)',
    'lua_newuserdatadtor(L, maximum_space_needed_to_align<U>(), [](lua_State*, void* x)')
if patched == text:
    sys.exit('LuaHelpers.h: destructor patch did not apply')
open(path, 'w', encoding='utf-8').write(patched)
EOF
    done_fetch luabridge3 "$BRIDGE_TAG"
fi
