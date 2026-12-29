# Downloads Monocypher (pinned release) into third_party\monocypher (gitignored) of the repo
# this one is a submodule of: monocypher.c/.h only.
# Used by the client core and the server for player keys (EdDSA sign/verify, BLAKE2b), docs/04 "Player keys".
$ErrorActionPreference = 'Stop'
$tag = '4.0.2'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not (Test-Path (Join-Path $root 'CMakeLists.txt'))) { throw 'run this from the shared\ folder inside a client or server checkout' }
$dest = Join-Path $root 'third_party\monocypher'
$stamp = Join-Path $dest 'VERSION.txt'
if ((Test-Path $stamp) -and ((Get-Content $stamp -Raw).Trim() -eq $tag)) { Write-Host "monocypher $tag already present: $dest"; exit 0 }
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("monocypher_" + [guid]::NewGuid())
New-Item -ItemType Directory -Force $tmp | Out-Null
$zip = Join-Path $tmp 'monocypher.zip'
Invoke-WebRequest "https://github.com/LoupVaillant/Monocypher/archive/refs/tags/$tag.zip" -OutFile $zip
Expand-Archive $zip -DestinationPath (Join-Path $tmp 'x')
$src = Get-ChildItem (Join-Path $tmp 'x') -Directory | Select-Object -First 1
if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
New-Item -ItemType Directory -Force $dest | Out-Null
Copy-Item (Join-Path $src.FullName 'src\monocypher.c') $dest
Copy-Item (Join-Path $src.FullName 'src\monocypher.h') $dest
Get-ChildItem $src.FullName -Filter 'LICEN*' | Copy-Item -Destination $dest
Set-Content $stamp $tag
Remove-Item -Recurse -Force $tmp
Write-Host "monocypher $tag installed to $dest"
