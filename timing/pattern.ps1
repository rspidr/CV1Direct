# Test: what decides the colour of the bottom bar at 105 Hz? Shows numbered pictures on the Rift
# (as a Windows monitor, 105 Hz override loaded) so the bar can be compared between them.
#   1 all black   2 all white   3 top 200 rows white   4 bottom 200 rows white   5 all blue
param([int]$Rounds = 3, [int]$Seconds = 10, [int[]]$Only = (1..5))   # -Only 1: show just that picture
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
& "$PSScriptRoot\setrate.ps1" 105
$screen = [System.Windows.Forms.Screen]::AllScreens | Where-Object { $_.Bounds.Width -eq 2160 -and $_.Bounds.Height -eq 1200 } | Select-Object -First 1
if (-not $screen) { throw 'Rift screen not found.' }
$f = New-Object System.Windows.Forms.Form
$f.FormBorderStyle = 'None'; $f.StartPosition = 'Manual'; $f.Bounds = $screen.Bounds; $f.TopMost = $true; $f.ShowInTaskbar = $false
$script:n = 1
$f.Add_Paint({
    param($s, $e)
    $g = $e.Graphics; $w = [System.Drawing.Brushes]::White
    $g.Clear($(if ($script:n -eq 2) { [System.Drawing.Color]::White } elseif ($script:n -eq 5) { [System.Drawing.Color]::FromArgb(0, 60, 200) } else { [System.Drawing.Color]::Black }))
    if ($script:n -eq 3) { $g.FillRectangle($w, 0, 0, 2160, 200) }
    if ($script:n -eq 4) { $g.FillRectangle($w, 0, 1000, 2160, 200) }
    # The number, once per eye, in mid grey so it shows on every background.
    $font = New-Object System.Drawing.Font('Segoe UI', 120)
    foreach ($x in 440, 1520) { $g.DrawString("$script:n", $font, [System.Drawing.Brushes]::Gray, $x, 450) }
    $font.Dispose()
})
$f.Show()
for ($r = 0; $r -lt $Rounds; $r++) {
    foreach ($i in $Only) {
        $script:n = $i; $f.Invalidate()
        for ($t = 0; $t -lt $Seconds * 5; $t++) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 200 }
    }
}
$f.Close()
