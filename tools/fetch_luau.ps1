# Downloads Luau and LuaBridge3 (pinned releases) into third_party\luau and third_party\luabridge3 (gitignored) of the repo
# this one is a submodule of.
# Used by the server's plugin system (docs/18): Luau's Common/Ast/Bytecode/Compiler/VM sources only,
# and LuaBridge3's header-only Source\LuaBridge.
$ErrorActionPreference = 'Stop'
# the hashes are of the .zip files, a tag can be moved
$luauTag = '0.740'
$luauSha256 = 'e47f511046e16d8ae7718a91aae6806e3803ad95df1a6d0fc89d6fa68997b431'
$bridgeTag = '3.0-rc12'
$bridgeSha256 = 'bb47517152076cd106036ffc4c12cc4f362e71cc49164af4519811e4bcd794df'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not (Test-Path (Join-Path $root 'CMakeLists.txt'))) { throw 'run this from the shared\ folder inside a client or server checkout' }

function Fetch-Archive([string]$name, [string]$tag, [string]$sha256, [string]$url, [string]$dest, [scriptblock]$copy) {
    $stamp = Join-Path $dest 'VERSION.txt'
    if ((Test-Path $stamp) -and ((Get-Content $stamp -Raw).Trim() -eq $tag)) { Write-Host "$name $tag already present: $dest"; return }
    $tmp = Join-Path ([IO.Path]::GetTempPath()) ("${name}_" + [guid]::NewGuid())
    New-Item -ItemType Directory -Force $tmp | Out-Null
    $zip = Join-Path $tmp "$name.zip"
    Invoke-WebRequest $url -OutFile $zip
    if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $sha256) { throw "$name $tag isn't the file we expect (SHA-256). Nothing was unpacked" }
    Expand-Archive $zip -DestinationPath (Join-Path $tmp 'x')
    $src = Get-ChildItem (Join-Path $tmp 'x') -Directory | Select-Object -First 1
    if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
    New-Item -ItemType Directory -Force $dest | Out-Null
    & $copy $src.FullName $dest
    Get-ChildItem $src.FullName -Filter 'LICEN*' | Copy-Item -Destination $dest
    Set-Content $stamp $tag
    Remove-Item -Recurse -Force $tmp
    Write-Host "$name $tag installed to $dest"
}

Fetch-Archive 'luau' $luauTag $luauSha256 "https://github.com/luau-lang/luau/archive/refs/tags/$luauTag.zip" (Join-Path $root 'third_party\luau') {
    param($src, $dest)
    foreach ($dir in 'Common', 'Ast', 'Bytecode', 'Compiler', 'VM') { Copy-Item -Recurse (Join-Path $src $dir) (Join-Path $dest $dir) }
}
Fetch-Archive 'luabridge3' $bridgeTag $bridgeSha256 "https://github.com/kunitoki/LuaBridge3/archive/refs/tags/$bridgeTag.zip" (Join-Path $root 'third_party\luabridge3') {
    param($src, $dest)
    Copy-Item -Recurse (Join-Path $src 'Source\LuaBridge') (Join-Path $dest 'LuaBridge')
    # Luau 0.740's lua_Destructor takes (lua_State*, void*); rc12 still passes (void*) lambdas to lua_newuserdatadtor.
    $helpers = Join-Path $dest 'LuaBridge\detail\LuaHelpers.h'
    $text = [IO.File]::ReadAllText($helpers)
    $patched = $text.Replace('lua_newuserdatadtor(L, sz, [](void* x)', 'lua_newuserdatadtor(L, sz, [](lua_State*, void* x)').
        Replace('lua_newuserdatadtor(L, maximum_space_needed_to_align<U>(), [](void* x)', 'lua_newuserdatadtor(L, maximum_space_needed_to_align<U>(), [](lua_State*, void* x)')
    if ($patched -eq $text) { throw "LuaHelpers.h: destructor patch did not apply" }
    [IO.File]::WriteAllText($helpers, $patched)
}
