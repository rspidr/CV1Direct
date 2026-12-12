$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$checks = @(
    (Join-Path $root 'CV1Direct.exe'),
    (Join-Path $PSScriptRoot 'driver\cv1-bindings\bin\win64\driver_cv1-bindings.dll'),
    (Join-Path $PSScriptRoot 'driver\cv1-bindings\driver.vrdrivermanifest'),
    (Join-Path $PSScriptRoot 'rate.ps1'),
    (Join-Path $PSScriptRoot 'widen.ps1'),
    (Join-Path $root 'cv1_override.ps1'),
    (Join-Path $root 'timing\distortion_table_default.txt')
)
$missing = @($checks | Where-Object { -not (Test-Path -LiteralPath $_) })
if ($missing) { $missing | ForEach-Object { "MISSING: $_" }; exit 1 }
$vrp = Join-Path $env:LOCALAPPDATA 'openvr\openvrpaths.vrpath'
if (-not (Test-Path $vrp)) { throw 'SteamVR has not created openvrpaths.vrpath yet.' }
try { $v = Get-Content $vrp -Raw | ConvertFrom-Json } catch { throw "SteamVR path file is invalid JSON." }
if (-not (Test-Path (Join-Path @($v.runtime)[0] 'bin\win64\vrstartup.exe'))) { throw 'SteamVR runtime is incomplete.' }
'Preflight OK.'
