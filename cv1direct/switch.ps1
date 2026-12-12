# Switches SteamVR between the cv1direct driver and the normal Oculus setup.
#   .\switch.ps1 -On    use cv1direct (start the Oculus runtime in ReLinked VR first)
#   .\switch.ps1 -Off   back to the normal Oculus driver
# It edits steamvr.vrsettings, keeping every other setting.
param([switch]$On, [switch]$Off, [switch]$Own, [switch]$NoStart)
$ErrorActionPreference = 'Stop'
if ($On -eq $Off) { throw 'Give exactly one of -On or -Off.' }

# SteamVR records where it and its settings live; Steam is not in the same place on every PC.
$vrpaths = "$env:LOCALAPPDATA\openvr\openvrpaths.vrpath"
if (-not (Test-Path $vrpaths)) { throw 'SteamVR has never been run on this PC. Install it and start it once first.' }
$vr = Get-Content $vrpaths -Raw | ConvertFrom-Json
$bin = Join-Path (@($vr.runtime)[0]) 'bin\win64'
$settings = Join-Path (@($vr.config)[0]) 'steamvr.vrsettings'
if (-not (Test-Path "$bin\vrpathreg.exe")) { throw "SteamVR not found at $bin" }
if (-not (Test-Path $settings)) { throw "SteamVR settings not found at $settings" }
# The Oculus installer records its folder in the registry; it is not always on C:.
$oculus = (Get-ItemProperty 'HKLM:\SOFTWARE\WOW6432Node\Oculus VR, LLC\Oculus' -ErrorAction SilentlyContinue).Base
if (-not $oculus) { $oculus = 'C:\Program Files\Oculus' }
if ($On -and -not (Test-Path (Join-Path $oculus 'Support\oculus-runtime\LibOVRRT64_1.dll'))) {
    throw "The Oculus PC software is not installed (looked in $oculus). The driver needs it for tracking: install it from meta.com/quest/setup, set up the Rift, then run this again."
}
$driver = "$PSScriptRoot\driver\cv1-bindings"

# SteamVR's stock oculus drivers must stay out (enable false below): the Oculus runtime allows one session
# per process, and when theirs fails they shut the runtime connection down, killing our tracking.

Get-Process vrmonitor, vrserver, vrcompositor, vrdashboard, vrwebhelper, vrstartup -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep 4

# Refresh the backup before every edit so it represents the immediately
# preceding user configuration rather than the first-ever run.
Copy-Item $settings "$settings.cv1direct-backup" -Force
# Edited as JSON: other tools (ReLinked VR) can add their own keys to the driver_oculus sections,
# which a fixed-text edit refused, so the switch never turned on.
$j = Get-Content $settings -Raw | ConvertFrom-Json
if (-not $j.PSObject.Properties['steamvr']) { $j | Add-Member -NotePropertyName steamvr -NotePropertyValue ([pscustomobject]@{}) }
foreach ($n in 'driver_oculus', 'driver_oculus_legacy') {
    if ($On) {
        if (-not $j.PSObject.Properties[$n]) { $j | Add-Member -NotePropertyName $n -NotePropertyValue ([pscustomobject]@{}) }
        $j.$n | Add-Member -NotePropertyName enable -NotePropertyValue $false -Force
    } elseif ($j.PSObject.Properties[$n]) {
        $j.$n.PSObject.Properties.Remove('enable')
        if (-not @($j.$n.PSObject.Properties).Count) { $j.PSObject.Properties.Remove($n) }
    }
}
if ($On) { $j.steamvr | Add-Member -NotePropertyName forcedDriver -NotePropertyValue 'cv1-bindings' -Force }
elseif ($j.steamvr.forcedDriver -eq 'cv1-bindings') { $j.steamvr.PSObject.Properties.Remove('forcedDriver') }
$binding = if ($j.PSObject.Properties['driver_cv1-bindings']) { $j.'driver_cv1-bindings' } else { $j | Add-Member -NotePropertyName 'driver_cv1-bindings' -NotePropertyValue ([pscustomobject]@{}) -PassThru | ForEach-Object { $_.'driver_cv1-bindings' } }
$binding | Add-Member -NotePropertyName driver_direct -NotePropertyValue ([int]($On -and $Own)) -Force
$raw = $j | ConvertTo-Json -Depth 20
$tmp = "$settings.$PID.tmp"
[IO.File]::WriteAllText($tmp, $raw, (New-Object Text.UTF8Encoding $false))
Move-Item -LiteralPath $tmp -Destination $settings -Force

# Drop registrations of this driver from other folders, e.g. after the project was moved:
# two copies registered would both try to load.
$registered = $vr.external_drivers
foreach ($d in @($registered)) {
    if ($d -and $d.TrimEnd('\') -ne $driver -and (Split-Path $d -Leaf) -in 'cv1-bindings','cv1direct') { & "$bin\vrpathreg.exe" removedriver $d }
}

# Register exactly one active copy, then verify SteamVR's registry before launching it.
if ($On) {
    & "$bin\vrpathreg.exe" removedriver $driver 2>$null
    & "$bin\vrpathreg.exe" adddriver $driver | Out-Null
    $registeredNow = Get-Content $vrpaths -Raw | ConvertFrom-Json
    if (@($registeredNow.external_drivers) -notcontains $driver) { throw "SteamVR did not register cv1direct at $driver" }
    $verify = Get-Content $settings -Raw | ConvertFrom-Json
    if ($verify.steamvr.forcedDriver -ne 'cv1-bindings') { throw 'SteamVR forcedDriver was not set to cv1-bindings.' }
} else { & "$bin\vrpathreg.exe" removedriver $driver }
if ($NoStart) {
    if ($On) { 'CV1 Direct enabled; SteamVR was not started.' } else { 'CV1 Direct disabled; SteamVR was not started.' }
} else {
    # Oculus/ReLinked can enumerate the USB HMD before Windows exposes the Rift monitor.
    # Starting SteamVR in that gap produces a misleading VRHMD-not-found error.
    if ($On) {
        $ready = $false
        for ($i = 0; $i -lt 20 -and -not $ready; $i++) {
            $ready = @(Get-PnpDevice -PresentOnly -Class Monitor -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match 'OVR0004' }).Count -gt 0
            if (-not $ready) { Start-Sleep -Milliseconds 500 }
        }
        if (-not $ready) { 'Warning: Rift monitor was not visible yet; starting SteamVR anyway.' }
    }
    if ($On) {
        $logRoot = @($vr.log)[0]
        if (-not $logRoot) { $logRoot = Join-Path ${env:ProgramFiles(x86)} 'Steam\logs' }
        $serverLog = Join-Path $logRoot 'vrserver.txt'
        $found = $false
        for ($attempt = 1; $attempt -le 2 -and -not $found; $attempt++) {
            Start-Process "$bin\vrstartup.exe"
            Start-Sleep -Seconds 2
            # vrstartup.exe can exit immediately when the Steam client is not
            # already running. Fall back to Steam's app launcher in that case.
            if (-not (Get-Process vrserver -ErrorAction SilentlyContinue)) {
                $steam = Get-Command steam.exe -ErrorAction SilentlyContinue
                if ($steam) { Start-Process $steam.Source -ArgumentList '-applaunch 250820' }
            }
            for ($i = 0; $i -lt 30 -and -not $found; $i++) {
                $serverRunning = Get-Process vrserver -ErrorAction SilentlyContinue
                if (Test-Path $serverLog) {
                    $found = @(Select-String -LiteralPath $serverLog -Pattern 'Loaded server driver cv1-bindings|Using existing HMD cv1-bindings' -ErrorAction SilentlyContinue).Count -gt 0
                }
                if (-not $found -and $serverRunning) { $found = $true }
                if (-not $found) { Start-Sleep -Seconds 1 }
            }
            if (-not $found -and $attempt -eq 1) {
                Get-Process vrmonitor,vrserver,vrcompositor,vrdashboard,vrwebhelper,vrstartup -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
                Start-Sleep -Seconds 3
            }
        }
        if ($found) { 'SteamVR confirmed cv1-bindings HMD.' } else { 'SteamVR started, but cv1-bindings HMD was not confirmed within 30 seconds.' }
    } else { Start-Process "$bin\vrstartup.exe"; 'SteamVR starting on the normal Oculus driver.' }
}
