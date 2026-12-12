# Rewrites the driver's lens table for a different rendered field of view.
# The lens map itself does not change: each panel point keeps its view direction, only the
# rectangle SteamVR renders grows, so the corners Oculus leaves black get filled.
# Values are tangents of the half angles. Oculus default: up 0.8895 down 1.1109 outer 0.9649 inner 0.7153.
# On the axes the default already reaches the panel edge; anything wider only shows off-axis.
#   .\widen.ps1                      moderate widening (default below)
#   .\widen.ps1 -Up 0.8895 -Down 1.1109 -Outer 0.9649 -Inner 0.7153    back to Oculus default
# Restart SteamVR afterwards. Source table: timing\distortion_table_default.txt (made by timing\qd.exe default).
param([double]$Up = 1.01, [double]$Down = 1.32, [double]$Outer = 1.13, [double]$Inner = 0.80)
$ErrorActionPreference = 'Stop'
$ci = [Globalization.CultureInfo]::InvariantCulture
foreach ($pair in @{'Up'=$Up;'Down'=$Down;'Outer'=$Outer;'Inner'=$Inner}.GetEnumerator()) {
    if ([double]::IsNaN($pair.Value) -or [double]::IsInfinity($pair.Value) -or $pair.Value -le 0 -or $pair.Value -gt 4) {
        throw "$($pair.Key) must be a finite tangent between 0 and 4."
    }
}
if ($Up + $Down -le 0 -or $Outer + $Inner -le 0) { throw 'FOV axes must have positive totals.' }
$src = "$PSScriptRoot\..\timing\distortion_table_default.txt"
$dst = "$PSScriptRoot\driver\cv1-bindings\resources\distortion_table.txt"
$lines = [IO.File]::ReadAllLines($src)
if ($lines[0] -notmatch '^cv1direct-distortion 1 (\d+)$') { throw 'not a cv1direct lens table' }
$g = [int]$Matches[1]
if ($lines.Count -lt 3 + 6 * $g * $g) { throw 'lens table is truncated' }

$out = New-Object Text.StringBuilder
[void]$out.Append("$($lines[0])`n")
$old = @(); $new = @()
foreach ($e in 0, 1) {
    $p = $lines[1 + $e].Split(' ')
    $old += , @(($p[2..5] | ForEach-Object { [double]::Parse($_, $ci) }))          # up down left right
    # Left eye: outer side is its left. Right eye: mirrored.
    $new += , @($Up, $Down, $(if ($e -eq 0) { $Outer } else { $Inner }), $(if ($e -eq 0) { $Inner } else { $Outer }))
    [void]$out.Append(('fov {0} {1} {2} {3} {4}' -f $e, $new[$e][0].ToString('F6', $ci), $new[$e][1].ToString('F6', $ci), $new[$e][2].ToString('F6', $ci), $new[$e][3].ToString('F6', $ci)) + "`n")
}
$n = 3
foreach ($e in 0, 1) {
    $o = $old[$e]; $w = $new[$e]
    for ($k = 0; $k -lt 3 * $g * $g; $k++) {
        $p = $lines[$n++].Split(' ')
        # texture coordinate -> view tangent with the old FOV -> texture coordinate with the new FOV
        $tx = [double]::Parse($p[0], $ci) * ($o[2] + $o[3]) - $o[2]
        $ty = [double]::Parse($p[1], $ci) * ($o[0] + $o[1]) - $o[0]
        [void]$out.Append((($tx + $w[2]) / ($w[2] + $w[3])).ToString('F6', $ci) + ' ' + (($ty + $w[0]) / ($w[0] + $w[1])).ToString('F6', $ci) + "`n")
    }
}
$tmp = "$dst.$PID.tmp"
[IO.File]::WriteAllText($tmp, $out.ToString(), (New-Object Text.UTF8Encoding $false))
Move-Item -LiteralPath $tmp -Destination $dst -Force

# Self-check: straight ahead (tangent 0) must land at the same panel node before and after.
$mid = 3 + 1 * $g * $g + [int]($g / 2) * $g + [int]($g / 2)
$a = $lines[$mid].Split(' '); $b = [IO.File]::ReadAllLines($dst)[$mid].Split(' ')
$ta = [double]::Parse($a[0], $ci) * ($old[0][2] + $old[0][3]) - $old[0][2]
$tb = [double]::Parse($b[0], $ci) * ($new[0][2] + $new[0][3]) - $new[0][2]
if ([Math]::Abs($ta - $tb) -gt 1e-4) { throw "self-check failed: centre tangent $ta became $tb" }
"wrote lens table for up $Up down $Down outer $Outer inner $Inner (centre tangent unchanged: $($tb.ToString('F4', $ci)))"
