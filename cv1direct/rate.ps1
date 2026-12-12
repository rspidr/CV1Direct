# Switches the Rift CV1 to another refresh rate in SteamVR (direct mode). Asks for admin once.
#   .\rate.ps1 -Hz 100 -FrontPorch 15 -RowShift 112   100 Hz (dark bar at the bottom, lens map fixed)
#   .\rate.ps1 -Hz 95 -FrontPorch 15 -RowShift 0      95 Hz (thin line at the bottom)
#   .\rate.ps1 -Hz 90                                 back to stock: override removed
# What it does: installs (or removes) the Windows EDID override, starts SteamVR once with direct mode
# off so the NVIDIA driver loads that EDID, then starts SteamVR normally at the new rate.
# -RowShift: rows the picture lands too high on the panel at this timing; the driver moves the lens map.
# Needs cv1direct switched on (On.bat) first.
param([ValidateRange(30, 200)][int]$Hz = 120, [double]$ClockMHz = 0, [int]$FrontPorch = 50, [double]$RowShift = 0, [int]$HBlank = 0, [int]$Rows = 1200, [int]$FrameLines = -1, [int]$BlankBottom = 0, [switch]$Interlaced, [ValidateRange(1280, 2160)][int]$Width = 2160, [int]$VSync = 0, [switch]$DryRun, [switch]$RestoreSafe, [switch]$NoRestart, [switch]$RawRows, [switch]$BlackBelowLine)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$log = "$root\override_log.txt"
Remove-Item -LiteralPath $log -Force -ErrorAction SilentlyContinue

if ($RestoreSafe) { $Hz = 90; $ClockMHz = 0; $FrontPorch = 50; $RowShift = 0; $HBlank = 0; $Rows = 1200; $VSync = 0; $Interlaced = $false }

# Original menu profile for 110 Hz. The row-wrap experiment is only enabled
# for rates above 110 Hz.
if ($Hz -eq 110) {
    $ClockMHz = 297.5
    $FrontPorch = 2
    $HBlank = 0
    $Rows = 1200
    $RowShift = 217
}

# Validate/build only. This avoids SteamVR discovery, stopping processes, elevation,
# registry writes, and display changes.
if ($DryRun) {
    $args = if ($Hz -eq 90) { @('-Revert', '-DryRun') } else { @('-Hz', $Hz, '-ClockMHz', $ClockMHz, '-FrontPorch', $FrontPorch, '-HBlank', $HBlank, '-Rows', $Rows, '-Width', $Width, '-VSync', $VSync, '-DryRun') + $(if ($Interlaced) { @('-Interlaced') } else { @() }) }
    & powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File "$root\cv1_override.ps1" @args
    exit $LASTEXITCODE
}

# Validate the EDID operation before stopping SteamVR. This keeps a cancelled UAC
# request or an invalid timing from leaving the headset session down.
$overrideArgs = if ($Hz -eq 90) { @('-Revert', '-DryRun') } else {
    @('-Hz', $Hz, '-ClockMHz', $ClockMHz, '-FrontPorch', $FrontPorch,
      '-HBlank', $HBlank, '-Rows', $Rows, '-Width', $Width, '-VSync', $VSync, '-DryRun') +
      $(if ($Interlaced) { @('-Interlaced') } else { @() })
}
$validation = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$root\cv1_override.ps1" @overrideArgs 2>&1
if ($LASTEXITCODE -ne 0) { throw ("Timing validation failed; SteamVR was not stopped.`n" + ($validation -join "`n")) }

# SteamVR records where it and its settings live; Steam is not in the same place on every PC.
$vrpaths = "$env:LOCALAPPDATA\openvr\openvrpaths.vrpath"
if (-not (Test-Path $vrpaths)) { throw 'SteamVR has never been run on this PC. Install it and start it once first.' }
$vr = Get-Content $vrpaths -Raw | ConvertFrom-Json
$bin = Join-Path (@($vr.runtime)[0]) 'bin\win64'
$settings = Join-Path (@($vr.config)[0]) 'steamvr.vrsettings'
$logs = @($vr.log)[0]
if (-not (Test-Path "$bin\vrstartup.exe")) { throw "SteamVR not found at $bin" }
if (-not (Test-Path $settings)) { throw "SteamVR settings not found at $settings" }

function Stop-Vr {
    Get-Process vrmonitor, vrserver, vrcompositor, vrdashboard, vrwebhelper, vrstartup -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    for ($i = 0; $i -lt 15; $i++) { if (-not (Get-Process vrserver, vrcompositor, vrmonitor -ErrorAction SilentlyContinue)) { break }; Start-Sleep -Seconds 1 }
    Start-Sleep -Seconds 3
}
function Start-Vr {
    Start-Process "$bin\vrstartup.exe"
    for ($i = 0; $i -lt 60; $i++) { if (Get-Process vrserver -ErrorAction SilentlyContinue) { return }; Start-Sleep -Milliseconds 250 }
    throw 'SteamVR did not start within 15 seconds.'
}
# Sets section.key in steamvr.vrsettings, keeping every other setting as it is.
function Set-Key($section, $key, $value) {
    $j = Get-Content $settings -Raw | ConvertFrom-Json
    if (-not $j.PSObject.Properties[$section]) { $j | Add-Member -NotePropertyName $section -NotePropertyValue ([pscustomobject]@{}) }
    $j.$section | Add-Member -NotePropertyName $key -NotePropertyValue $value -Force
    $tmp = "$settings.$PID.tmp"
    [IO.File]::WriteAllText($tmp, ($j | ConvertTo-Json -Depth 20), (New-Object Text.UTF8Encoding $false))
    Move-Item -LiteralPath $tmp -Destination $settings -Force
}

if (-not $NoRestart) { Stop-Vr }
# SteamVR must load the driver from this folder. After unzipping a newer copy somewhere else it still
# points at the old one, whose driver draws the new rates wrong. Same clean-up as switch.ps1.
$driver = "$PSScriptRoot\driver\cv1-bindings"
$others = @($vr.external_drivers) | Where-Object { $_ -and (Split-Path $_ -Leaf) -eq 'cv1-bindings' -and $_.TrimEnd('\') -ne $driver }
$on = (Get-Content $settings -Raw | ConvertFrom-Json).steamvr.forcedDriver -eq 'cv1-bindings'   # only while the driver is switched on
if ($on -and ($others -or @($vr.external_drivers) -notcontains $driver)) {
    foreach ($d in $others) { & "$bin\vrpathreg.exe" removedriver $d }
    & "$bin\vrpathreg.exe" adddriver $driver
    "Driver now loads from $driver"
}
$elevatedArgs = if ($Hz -eq 90) { @('-NoProfile','-ExecutionPolicy','Bypass','-File',"$root\cv1_override.ps1",'-Revert') } else {
    @('-NoProfile','-ExecutionPolicy','Bypass','-File',"$root\cv1_override.ps1",'-Hz',$Hz,'-ClockMHz',$ClockMHz,'-FrontPorch',$FrontPorch,'-HBlank',$HBlank,'-Rows',$Rows,'-Width',$Width,'-VSync',$VSync) + $(if ($Interlaced) { @('-Interlaced') } else { @() })
}
$elevatedOut = "$log.out"; $elevatedErr = "$log.err"
Remove-Item $elevatedOut,$elevatedErr -Force -ErrorAction SilentlyContinue
$elevated = Start-Process powershell -Verb RunAs -Wait -WindowStyle Hidden -ArgumentList $elevatedArgs -PassThru
if ($elevated.ExitCode -ne 0) { throw "The elevated EDID operation failed with exit code $($elevated.ExitCode). SteamVR left off." }
"Elevated EDID operation completed successfully." | Set-Content $log -Encoding utf8

# The Rift's EDID id (vendor 53822 "OVR", product 4) must be in SteamVR's direct-mode list for the
# off/on switch to reach it. SteamVR ships its own headsets in the first slots (4 of them); the Rift goes
# after those, the layout this was proven with. An entry an older version put in a low slot is removed.
$base = 4
try { $base = [int](Get-Content (Join-Path (@($vr.runtime)[0]) 'resources\settings\default.vrsettings') -Raw | ConvertFrom-Json).direct_mode.count } catch { }
$j = Get-Content $settings -Raw | ConvertFrom-Json
if (-not $j.PSObject.Properties['direct_mode']) { $j | Add-Member -NotePropertyName direct_mode -NotePropertyValue ([pscustomobject]@{}) }
$dm = $j.direct_mode
$count = if ($dm.count) { [int]$dm.count } else { 0 }
for ($i = 0; $i -lt $base; $i++) {
    if ($dm."edidVid$i" -eq 53822 -and $dm."edidPid$i" -eq 4) { $dm.PSObject.Properties.Remove("edidVid$i"); $dm.PSObject.Properties.Remove("edidPid$i") }
}
$slot = [math]::Max($count, $base)
for ($i = $base; $i -lt $count; $i++) { if ($dm."edidVid$i" -eq 53822 -and $dm."edidPid$i" -eq 4) { $slot = $i; break } }
$dm | Add-Member -NotePropertyName count -NotePropertyValue ([math]::Max($count, $slot + 1)) -Force
$dm | Add-Member -NotePropertyName "edidVid$slot" -NotePropertyValue 53822 -Force
$dm | Add-Member -NotePropertyName "edidPid$slot" -NotePropertyValue 4 -Force
$settingsTmp = "$settings.$PID.$([guid]::NewGuid().ToString('N')).tmp"
[IO.File]::WriteAllText($settingsTmp, ($j | ConvertTo-Json -Depth 20), (New-Object Text.UTF8Encoding $false))
Move-Item -LiteralPath $settingsTmp -Destination $settings -Force
Set-Key 'steamvr' 'preferredRefreshRate' $Hz
Set-Key 'cv1-bindings_display' 'display_frequency' $Hz
Set-Key 'driver_cv1-bindings' 'row_shift' $RowShift
# Keep the geometric map linear. Packing the missing rows causes visible vertical
# squashing during head movement on some CV1 panels.
Set-Key 'driver_cv1-bindings' 'edge_squeeze' 0.0
# Keep wrapped rows visible; red-line experiments must change timing/alignment,
# never hide picture rows.
Set-Key 'driver_cv1-bindings' 'black_below_line' $(if ($BlackBelowLine) { 1 } else { 0 })
Set-Key 'driver_cv1-bindings' 'blank_bottom' $BlankBottom
# Preserve the earlier stable 120 Hz mapping; this is separate from black_below_line.
Set-Key 'driver_cv1-bindings' 'black_strips' $(if ($Hz -le 110 -or $RawRows) { 0 } else { 1 })
# Preserve the user's menu choice for the transition line.
# Keep the compositor image height matched to the proven panel timing.
Set-Key 'cv1-bindings_display' 'window_height' $Rows
Set-Key 'cv1-bindings_display' 'window_width' $Width
# Lines per frame from the same dry-run validation that approved the EDID.
# The old code searched $log, but the elevated child never wrote its console output
# there, so every experimental rate was incorrectly applied with frame_lines = 0.
$validationText = $validation -join "`n"
$lines = if ($Hz -lt 110) {
    0
} elseif ($FrameLines -ge 0) {
    $FrameLines
} else {
    if ($validationText -notmatch 'V total (\d+)') { throw 'Timing validation did not report a vertical total; SteamVR was not restarted.' }
    [int]$Matches[1]
}
if ($lines -lt 0 -or $lines -gt 1500) { throw "FrameLines must be between 0 and 1500." }
Set-Key 'driver_cv1-bindings' 'frame_lines' $lines

# One off/on round. True if SteamVR then reports the headset running at the new rate.
function Switch-Once {
    Set-Key 'direct_mode' 'enable' $false
    try {
        Start-Vr
        # The override only loads once Windows shows the Rift as a monitor; right after plugging in that takes longer.
        for ($i = 0; $i -lt 30; $i++) { if (Get-PnpDevice -PresentOnly -Class Monitor -ErrorAction SilentlyContinue | Where-Object InstanceId -match 'OVR0004') { break }; Start-Sleep -Seconds 1 }
        Start-Sleep -Seconds 3
        Stop-Vr
    }
    # Never leave direct mode off: the headset would stay a plain Windows monitor showing the desktop.
    finally { Set-Key 'direct_mode' 'enable' $true }
    $compositor = "$logs\vrcompositor.txt"
    $skip = @(Get-Content $compositor -ErrorAction SilentlyContinue).Count
    Start-Vr
    $hit = $null
    $failure = $false
    for ($i = 0; $i -lt 20 -and -not $hit; $i++) {
        $all = @(Get-Content $compositor -ErrorAction SilentlyContinue)
        if ($all.Count -lt $skip) { $skip = 0 }   # SteamVR started a new log file
        $new = $all | Select-Object -Skip $skip
        if ($new | Where-Object { $_ -match 'Failed to start compositor|DISPLAY_IN_USE|InvalidOutputDesktop|CreateDriverDirectModeResolveTextures' }) { $failure = $true; break }
        $hit = $new | Where-Object { $_ -match 'Current headset frequency' } | Select-Object -First 1
        if (-not $hit) { Start-Sleep -Seconds 1 }
    }
    $hit
    return (-not $failure -and $hit -match 'frequency: ([\d.]+)Hz' -and [math]::Abs([double]$Matches[1] - $Hz) -lt 1)
}

if ($NoRestart) {
    Write-Output "Timing/settings applied without restarting SteamVR. Restart SteamVR or replug only if the display does not update."
    exit 0
}
# Our own compositor (driver_direct 1) needs the Rift as a plain Windows monitor, so SteamVR's direct
# mode stays off, and it reports the rate it really holds in vrserver.txt instead of vrcompositor.txt.
function Switch-Own {
    # The graphics driver only re-reads the EDID (and the new mode) when the headset comes back from
    # SteamVR's direct mode, so hide it once, then show it to Windows again for our compositor.
    Set-Key 'direct_mode' 'enable' $true
    try { Start-Vr; Start-Sleep -Seconds 8; Stop-Vr }
    finally { Set-Key 'direct_mode' 'enable' $false }
    for ($i = 0; $i -lt 30; $i++) { if (Get-PnpDevice -PresentOnly -Class Monitor -ErrorAction SilentlyContinue | Where-Object InstanceId -match 'OVR0004') { break }; Start-Sleep -Seconds 1 }
    Start-Sleep -Seconds 3
    $server = "$logs\vrserver.txt"
    $pattern = 'direct: full screen mode|direct: no \d+x\d+ monitor'
    # SteamVR starts a new log file on each launch, so compare against the last such line, not a line count.
    $before = Select-String -Path $server -Pattern $pattern -ErrorAction SilentlyContinue | Select-Object -Last 1 | ForEach-Object { $_.Line }
    Start-Vr
    $hit = $null
    for ($i = 0; $i -lt 40 -and -not $hit; $i++) {
        $last = Select-String -Path $server -Pattern $pattern -ErrorAction SilentlyContinue | Select-Object -Last 1 | ForEach-Object { $_.Line }
        if ($last -and $last -ne $before) { $hit = $last } else { Start-Sleep -Seconds 1 }
    }
    $hit
    return ($hit -match 'at ([\d.]+) Hz' -and [math]::Abs([double]$Matches[1] - $Hz) -lt 1)
}
$own = $false
try { $own = [double]((Get-Content $settings -Raw | ConvertFrom-Json).'driver_cv1-bindings'.driver_direct) -ne 0 } catch { }

# If the graphics driver kept the old timing (headset was already a plain monitor, or was slow to show
# up), SteamVR cannot open the display (error 436). A second round reloads it.
$ok = $false
for ($try = 1; $try -le 2 -and -not $ok; $try++) {
    if ($own) { Stop-Vr; $out = @(Switch-Own) } else { $out = @(Switch-Once) }
    $ok = $out[-1]; $out | Select-Object -SkipLast 1
}
# What SteamVR said about the display, kept next to the menu for troubleshooting.
Select-String -Path "$logs\vrcompositor.txt" -Pattern 'irect mode|Current headset frequency|Failed to start|Selected: width|on desktop|Creating nvapi' |
    Select-Object -Last 25 | ForEach-Object { $_.Line } | Set-Content "$root\rate_log.txt" -Encoding utf8
# Which driver copy SteamVR loaded and what it set up: an old copy left in another folder draws the picture wrong.
@("asked for: $Hz Hz, $Rows rows, shift $RowShift, $lines lines", "script folder: $PSScriptRoot", "registered drivers: $(@($vr.external_drivers) -join '; ')") +
    @(Select-String -Path "$logs\vrserver.txt" -Pattern 'lens map moved|driver_cv1-bindings' | Select-Object -Last 4 | ForEach-Object { $_.Line }) |
    Add-Content "$root\rate_log.txt" -Encoding utf8
if (-not $ok) {
    # Leave the headset usable: remove the EDID override first, then restore the
    # stock 1200-row/90 Hz SteamVR profile. Keeping a rejected override installed
    # can leave Windows presenting a mode the headset cannot enumerate.
    Stop-Vr
    $revertLog = "$log.revert"
    Remove-Item -LiteralPath $revertLog -Force -ErrorAction SilentlyContinue
    $reverted = Start-Process powershell -Verb RunAs -Wait -WindowStyle Hidden -ArgumentList @('-NoProfile','-ExecutionPolicy','Bypass','-File',"$root\cv1_override.ps1",'-Revert') -PassThru
    if ($reverted.ExitCode -ne 0) { throw "$Hz Hz failed and the EDID override could not be reverted. Do not replug the headset; run cv1_override.ps1 -Revert as administrator." }
    'EDID override rollback completed.' | Set-Content $revertLog -Encoding utf8
    Set-Key 'steamvr' 'preferredRefreshRate' 90
    Set-Key 'cv1-bindings_display' 'display_frequency' 90
    Set-Key 'cv1-bindings_display' 'window_height' 1200
    Set-Key 'cv1-bindings_display' 'window_width' 2160
    Set-Key 'driver_cv1-bindings' 'row_shift' 0
    Set-Key 'driver_cv1-bindings' 'frame_lines' 0
    Set-Key 'driver_cv1-bindings' 'black_strips' 1
    Set-Key 'driver_cv1-bindings' 'black_below_line' 0
    Set-Key 'driver_cv1-bindings' 'blank_bottom' 0
    Set-Key 'driver_cv1-bindings' 'edge_squeeze' 0
    Start-Vr
    throw "$Hz Hz failed, back on 90. Replug HDMI, Apply again."   # short: the menu shows one line
}
Select-String -Path "$logs\vrserver.txt" -Pattern 'lens map moved' | Select-Object -Last 1 | ForEach-Object { $_.Line }
