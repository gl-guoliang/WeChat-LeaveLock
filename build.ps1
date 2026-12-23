param(
    [string]$OutDir = (Join-Path $PSScriptRoot 'build'),
    [string]$Zig = 'zig'
)
$ErrorActionPreference = 'Stop'
$src = Join-Path $PSScriptRoot 'src'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$exe = Join-Path $OutDir 'WeChatLock.exe'
$verify = Join-Path $OutDir 'verify.exe'

$appArgs = @(
    'cc', '-target', 'x86_64-windows-gnu', '-Os', '-s', '-municode',
    '-Wl,--subsystem,windows', '-Wall', '-Wextra', '-Werror', '-Wno-unused-command-line-argument',
    (Join-Path $src 'main.c'), (Join-Path $src 'app.rc'),
    '-o', $exe,
    '-luser32', '-lshell32', '-lgdi32', '-ladvapi32', '-lwtsapi32', '-lcomctl32', '-lole32', '-loleaut32'
)
Push-Location $OutDir
try {
    & $Zig @appArgs
    if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }
    & $Zig cc -target x86_64-windows-gnu -Os -s -Wall -Wextra -Wno-unused-variable (Join-Path $src 'tests.c') -o $verify
    if ($LASTEXITCODE -ne 0) { throw "tests build failed ($LASTEXITCODE)" }
    & $verify
    if ($LASTEXITCODE -ne 0) { throw "tests failed ($LASTEXITCODE)" }
} finally { Pop-Location }

$item = Get-Item -LiteralPath $exe
$hash = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLower()
Write-Host ("built {0}  {1} bytes  sha256={2}" -f $item.FullName, $item.Length, $hash)
