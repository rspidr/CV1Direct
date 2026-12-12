# Test: do the panel rows that 105 Hz never reaches keep what 90 Hz last drew there?
# Makes the Rift a normal Windows monitor, then repeats: black at 90 Hz, switch live to 105 Hz, blue.
# If the bottom bar is black during blue, the rows hold their picture and the bar can be primed dark.
# Leaves SteamVR in the "direct mode off" state; run cv1direct\rate.ps1 afterwards to go back.
param([int]$Cycles = 4, [switch]$NoSetup)   # -NoSetup: Rift is already a Windows monitor with the 105 Hz override
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$log = "$root\override_log.txt"
$vr = Get-Content "$env:LOCALAPPDATA\openvr\openvrpaths.vrpath" -Raw | ConvertFrom-Json
$bin = Join-Path (@($vr.runtime)[0]) 'bin\win64'
$settings = Join-Path (@($vr.config)[0]) 'steamvr.vrsettings'

if (-not $NoSetup) {
Get-Process vrmonitor, vrserver, vrcompositor, vrdashboard, vrwebhelper, vrstartup -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 5
Start-Process powershell -Verb RunAs -Wait -WindowStyle Hidden -ArgumentList "-NoProfile -ExecutionPolicy Bypass -Command `"& '$root\cv1_override.ps1' -Hz 105 -FrontPorch 15 *> '$log'`""
Get-Content $log
if ((Get-Content $log -Raw) -notmatch 'Override installed') { throw 'Override not installed.' }
$j = Get-Content $settings -Raw | ConvertFrom-Json
$j.direct_mode.enable = $false
[IO.File]::WriteAllText($settings, ($j | ConvertTo-Json -Depth 20), (New-Object Text.UTF8Encoding $false))
Start-Process "$bin\vrstartup.exe"
for ($i = 0; $i -lt 40; $i++) { if (Get-PnpDevice -PresentOnly -Class Monitor -ErrorAction SilentlyContinue | Where-Object InstanceId -match 'OVR0004') { break }; Start-Sleep -Seconds 1 }
Start-Sleep -Seconds 6
}

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
& "$PSScriptRoot\setrate.ps1" 90
$screen = [System.Windows.Forms.Screen]::AllScreens | Where-Object { $_.Bounds.Width -eq 2160 -and $_.Bounds.Height -eq 1200 } | Select-Object -First 1
if (-not $screen) { throw 'Rift screen not found.' }
$f = New-Object System.Windows.Forms.Form
$f.FormBorderStyle = 'None'; $f.StartPosition = 'Manual'; $f.Bounds = $screen.Bounds; $f.TopMost = $true; $f.BackColor = 'Black'; $f.ShowInTaskbar = $false
$f.Show()
function Hold($seconds) { for ($i = 0; $i -lt $seconds * 5; $i++) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 200 } }
for ($c = 1; $c -le $Cycles; $c++) {
    $f.BackColor = 'Black'; & "$PSScriptRoot\setrate.ps1" 90; Hold 12
    & "$PSScriptRoot\setrate.ps1" 105
    $f.BackColor = [System.Drawing.Color]::FromArgb(0, 60, 200); Hold 20
    "cycle $c done"
}
$f.Close()
