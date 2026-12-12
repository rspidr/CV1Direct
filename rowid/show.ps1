# Shows a row-ID pattern on the Rift 1:1 (no scaling) while the Rift runs as a normal Windows monitor,
# then grabs what Windows composited on that screen to rowid\captures\screen_<Hz>hz.png so the PC side
# can be checked pixel-exact against the source PNG. Esc or a click closes it.
#   .\show.ps1 -Hz 90 -Desktop    first time: turns SteamVR direct mode off so the Rift becomes a monitor
#   .\show.ps1 -Hz 100            Rift is already a monitor with the right override loaded
# Uses only Windows display settings and the EDID override already installed; nothing is written to the
# headset. Go back to SteamVR afterwards with cv1direct\rate.ps1 (it turns direct mode back on).
param([Parameter(Mandatory)][ValidateSet(90, 100, 110, 120, 130, 144)][int]$Hz, [switch]$Desktop, [int]$Seconds = 600)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$png = "$PSScriptRoot\patterns\pattern_${Hz}hz.png"
if (-not (Test-Path $png)) { throw "Missing $png - run: python rowid.py gen --out patterns" }
$rows = (Get-Content "$PSScriptRoot\patterns\pattern_${Hz}hz.json" -Raw | ConvertFrom-Json).rows

# Physical pixels: without this, Windows display scaling would resize the picture.
Add-Type -Namespace W -Name Dpi -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);'
[void][W.Dpi]::SetProcessDpiAwarenessContext([IntPtr]-4)   # per-monitor v2
Add-Type -AssemblyName System.Windows.Forms, System.Drawing

if ($Desktop) {   # same steps as timing\prime.ps1
    $vr = Get-Content "$env:LOCALAPPDATA\openvr\openvrpaths.vrpath" -Raw | ConvertFrom-Json
    $bin = Join-Path (@($vr.runtime)[0]) 'bin\win64'
    $settings = Join-Path (@($vr.config)[0]) 'steamvr.vrsettings'
    Get-Process vrmonitor, vrserver, vrcompositor, vrdashboard, vrwebhelper, vrstartup -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 5
    $j = Get-Content $settings -Raw | ConvertFrom-Json
    $j.direct_mode.enable = $false
    [IO.File]::WriteAllText($settings, ($j | ConvertTo-Json -Depth 20), (New-Object Text.UTF8Encoding $false))
    Start-Process "$bin\vrstartup.exe"
    for ($i = 0; $i -lt 40; $i++) { if (Get-PnpDevice -PresentOnly -Class Monitor -ErrorAction SilentlyContinue | Where-Object InstanceId -match 'OVR0004') { break }; Start-Sleep -Seconds 1 }
    Start-Sleep -Seconds 6
}

& "$root\timing\setrate.ps1" $Hz -Height $rows
if ($LASTEXITCODE) { throw "Windows did not accept 2160x$rows at $Hz Hz. Install that rate's override first (cv1direct\rate.ps1)." }
$screen = $null
for ($i = 0; $i -lt 30 -and -not $screen; $i++) {
    $screen = [System.Windows.Forms.Screen]::AllScreens |
        Where-Object { $_.Bounds.Width -eq 2160 -and $_.Bounds.Height -eq $rows } |
        Select-Object -First 1
    if (-not $screen) { Start-Sleep -Seconds 1 }
}
if (-not $screen) { throw "No 2160x$rows screen found." }

$img = [System.Drawing.Image]::FromFile($png)
$f = New-Object System.Windows.Forms.Form
$f.FormBorderStyle = 'None'; $f.StartPosition = 'Manual'; $f.AutoScaleMode = 'None'
$f.SetBounds($screen.Bounds.X, $screen.Bounds.Y, $screen.Bounds.Width, $screen.Bounds.Height)
$f.TopMost = $true
$f.ShowInTaskbar = $false; $f.BackColor = 'Black'; $f.KeyPreview = $true
$f.Add_Paint({ param($s, $e)
    $e.Graphics.InterpolationMode = 'NearestNeighbor'; $e.Graphics.PixelOffsetMode = 'Half'
    # explicit source and target pixel rectangles: ignores any DPI tag in the PNG
    $e.Graphics.DrawImage($img, (New-Object System.Drawing.Rectangle 0, 0, 2160, $rows), 0, 0, 2160, $rows, 'Pixel') })
$f.Add_KeyDown({ if ($_.KeyCode -eq 'Escape') { $f.Close() } })
$f.Add_Click({ $f.Close() })
$f.Show(); $f.BringToFront(); $f.Activate()
for ($i = 0; $i -lt 15; $i++) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 200 }

New-Item -ItemType Directory -Force "$PSScriptRoot\captures" | Out-Null
$bmp = New-Object System.Drawing.Bitmap 2160, $rows
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($screen.Bounds.X, $screen.Bounds.Y, 0, 0, $bmp.Size)
$bmp.Save("$PSScriptRoot\captures\screen_${Hz}hz.png", [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
"Showing $png on $($screen.DeviceName). Screen grab: rowid\captures\screen_${Hz}hz.png. Esc or click to close."

$end = (Get-Date).AddSeconds($Seconds)
while ($f.Visible -and (Get-Date) -lt $end) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 50 }
$f.Close(); $img.Dispose()
