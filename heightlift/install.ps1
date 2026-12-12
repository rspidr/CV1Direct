# Installs or removes the cv1-touch-controllers SteamVR add-on driver. Close SteamVR first.
#   .\install.ps1            install
#   .\install.ps1 -Remove    take the driver out of SteamVR again
# The height itself is chosen in Addon.exe.
param([switch]$Remove)
$ErrorActionPreference = 'Stop'

if (Get-Process vrserver -ErrorAction SilentlyContinue) { throw 'SteamVR is running. Close it, then run this again.' }
$paths = "$env:LOCALAPPDATA\openvr\openvrpaths.vrpath"
if (-not (Test-Path $paths)) { throw 'SteamVR has never been run on this PC. Install it and start it once first.' }
$vr = Get-Content $paths -Raw | ConvertFrom-Json
$reg = Join-Path $vr.runtime[0] 'bin\win64\vrpathreg.exe'
$settings = Join-Path $vr.config[0] 'steamvr.vrsettings'
$driver = Join-Path $PSScriptRoot 'driver\cv1-touch-controllers'
if (-not (Test-Path $reg)) { throw "SteamVR not found at $($vr.runtime[0])" }

if ($Remove) {
    & $reg removedriver $driver
    'Removed. SteamVR no longer loads cv1-touch-controllers.'
    return
}
if (-not (Test-Path "$driver\bin\win64\driver_cv1-touch-controllers.dll")) { throw 'driver_cv1-touch-controllers.dll is missing. Keep this script next to the driver folder.' }
& $reg adddriver $driver

# SteamVR loads add-on drivers only with activateMultipleDrivers on. The first run keeps a copy of the settings.
$j = Get-Content $settings -Raw | ConvertFrom-Json
if (-not $j.steamvr.activateMultipleDrivers) {
    if (-not (Test-Path "$settings.cv1-touch-controllers-backup")) { Copy-Item $settings "$settings.cv1-touch-controllers-backup" }
    if (-not $j.PSObject.Properties['steamvr']) { $j | Add-Member -NotePropertyName steamvr -NotePropertyValue ([pscustomobject]@{}) }
    $j.steamvr | Add-Member -NotePropertyName activateMultipleDrivers -NotePropertyValue $true -Force
    $text = $j | ConvertTo-Json -Depth 20
    $null = $text | ConvertFrom-Json   # refuse to write anything that does not read back
    [IO.File]::WriteAllText($settings, $text)
}
'Installed. Start SteamVR, then pick the height in Addon.exe.'
