# Read-only: every 5 s for 2 minutes, records which monitors Windows and the NVIDIA driver see and the
# mode each one runs, to timing\watch_log.txt. For finding out what happens when a monitor is plugged in.
$out = "$PSScriptRoot\watch_log.txt"
"started $(Get-Date -Format T)" | Set-Content $out -Encoding utf8
for ($i = 0; $i -lt 24; $i++) {
    "---- $(Get-Date -Format T)" | Add-Content $out -Encoding utf8
    Get-PnpDevice -PresentOnly -Class Monitor -ErrorAction SilentlyContinue | ForEach-Object { "pnp: $($_.FriendlyName) | $($_.InstanceId) | $($_.Status)" } | Add-Content $out -Encoding utf8
    & "$PSScriptRoot\nvedid.exe" 2>&1 | Where-Object { $_ -match 'EDID ok|flags 0x[0-9A-F]*[1-9A-F][0-9A-F]{2}:' } | ForEach-Object { "nv: $_" } | Add-Content $out -Encoding utf8
    & "$PSScriptRoot\displays.ps1" 2>&1 | ForEach-Object { "win: $_" } | Add-Content $out -Encoding utf8
    Start-Sleep -Seconds 5
}
"done $(Get-Date -Format T)" | Add-Content $out -Encoding utf8
