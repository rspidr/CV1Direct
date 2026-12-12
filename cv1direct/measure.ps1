# Measures the Touch controller offsets against the stock driver, then starts cv1direct.
# Hold both Touch controllers, awake, in view of the sensors while it runs (about 1 minute).
# The Oculus runtime must already be running (ReLinked VR).
$ErrorActionPreference = 'Stop'
$timing = "$PSScriptRoot\..\timing"
$res = "$PSScriptRoot\driver\cv1-bindings\resources"
$log = "$timing\measure_log.txt"
function Note($t) { "$(Get-Date -Format HH:mm:ss) $t" | Add-Content $log -PassThru }
Set-Content $log ''

Get-Process vrmonitor, vrserver, vrcompositor, vrdashboard, vrwebhelper, vrstartup -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep 4

# The lens table is made separately by timing\qd.exe; that needs SteamVR running (error -1006 without it).
Note 'controllers: starting SteamVR on the stock driver'
& "$PSScriptRoot\switch.ps1" -Off | Out-Null
$ok = $false
foreach ($try in 1..30) {   # SteamVR needs a while to come up
    Start-Sleep 6
    & "$timing\offset.exe" "$res\controller_offset.txt" *> "$timing\offset_log.txt"
    if ($LASTEXITCODE -eq 0) { $ok = $true; break }
    if (Select-String -Path "$timing\offset_log.txt" -Pattern 'not tracked' -Quiet) { break }   # waited 3 minutes already
}
Get-Content "$timing\offset_log.txt" | Add-Content $log
if (-not $ok) { Note 'controller offset FAILED (lens table is still in place)' }

Note 'starting SteamVR on cv1direct'
& "$PSScriptRoot\switch.ps1" -On | Out-Null
Note 'done'

