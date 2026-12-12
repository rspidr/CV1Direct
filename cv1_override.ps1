# Installs or removes an EDID override for the Rift CV1 that shortens vertical
# blanking to raise the refresh rate at the stock 296.75 MHz pixel clock.
# Same registry mechanism CRU uses (EDID_OVERRIDE). Needs an elevated shell.
#   .\cv1_override.ps1 -Hz 95          install (95, 100 or 105)
#   .\cv1_override.ps1 -Hz 95 -DryRun  build and verify only, write nothing
#   .\cv1_override.ps1 -Revert         remove the override, back to stock 90 Hz
#   .\cv1_override.ps1 -Hz 110 -ClockMHz 311   above 105 the stock pixel clock runs out of blank lines,
#                                              so a faster clock is needed (headset declares 320 max)
#   .\cv1_override.ps1 -Hz 95 -FrontPorch 1   move the sync pulse to the start of the blank lines, so
#                                              more of them come after it (stock front porch is 50)
param([ValidateRange(30, 200)][int]$Hz, [double]$ClockMHz = 0, [ValidateRange(0, 63)][int]$FrontPorch = 50, [int]$HBlank = 0, [ValidateRange(600, 4095)][int]$Rows = 1200, [ValidateRange(1280, 2160)][int]$Width = 2160, [ValidateRange(0, 63)][int]$VSync = 0, [switch]$Interlaced, [switch]$Revert, [switch]$DryRun, [string]$Instance)
$ErrorActionPreference = 'Stop'

# Windows keeps one entry per graphics port the headset was ever plugged into, and only the one in use
# counts. Which one that is cannot be told from here, so every entry gets the override.
$all = @(Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Enum\DISPLAY\OVR0004' -ErrorAction SilentlyContinue)
if (-not $Instance -and $all.Count -gt 1) {
    foreach ($d in $all) {
        "Rift display entry $($d.PSChildName):"
        try { & $PSCommandPath @PSBoundParameters -Instance $d.PSChildName } catch { "  skipped: $($_.Exception.Message)" }
    }
    return
}
$dev = $all | Where-Object { -not $Instance -or $_.PSChildName -eq $Instance } | Select-Object -First 1
if (-not $dev) { throw 'Windows has no Rift display entry (OVR0004). Plug the headset in, start SteamVR once on cv1direct, then try again.' }
$params = "$($dev.PSPath)\Device Parameters"
$ovr = "$params\EDID_OVERRIDE"

if ($Revert) {
    if ($DryRun) {
        if (Test-Path $ovr) { 'Dry run: an EDID override is present and would be removed.' }
        else { 'Dry run: no EDID override installed.' }
        return
    }
    if (Test-Path $ovr) { Remove-Item $ovr -Recurse -Force; 'Override removed. Replug the headset or restart.' }
    else { 'No override installed.' }
    return
}
if (-not $Hz) { throw 'Give -Hz 91..120, or -Revert.' }

# Always build from the headset's own EDID, never from a previous override.
$e = [int[]](Get-ItemProperty -Path $params -Name EDID).EDID
# Some PCs store only the base block (128 bytes). Every byte edited here is in it.
if ($e.Length -ne 128 -and $e.Length -ne 256) { throw "Expected a 128 or 256-byte EDID, got $($e.Length)" }
# NVIDIA ignores an override whose extension block is missing (the base block says 1 follows).
# Rift CV1 extension: HDMI vendor block, 300 MHz max TMDS; no serial, same on every CV1.
if ($e.Length -eq 128 -and $e[126] -eq 1) { $e += [int[]](@(2,3,13,0,0x68,3,12,0,16,0,0,0x3C) + @(0) * 115 + @(0x2B)); 'Added the CV1 extension block (Windows stored only 128 bytes).' }

function Get-Rate($d) {
    $pclk = ($d[0] + ($d[1] -shl 8)) * 10000
    $hTot = $d[2] + (($d[4] -shr 4) -shl 8) + $d[3] + (($d[4] -band 0x0F) -shl 8)
    $vTot = $d[5] + (($d[7] -shr 4) -shl 8) + $d[6] + (($d[7] -band 0x0F) -shl 8)
    $pclk / ($hTot * $vTot)
}

# Once an override is active Windows stores the overridden EDID here too: then the stock 90 Hz
# mode sits in the fallback slot at offset 90 instead of first.
$native = $e[54..71]
$fresh = [math]::Abs((Get-Rate $native) - 90) -le 0.1
if (-not $fresh) { $native = $e[90..107] }
if ([math]::Abs((Get-Rate $native) - 90) -gt 0.1) { throw 'No stock 90 Hz CV1 mode found in the EDID.' }

# The vertical total changes (front porch 50 and sync 2 stay, back porch shrinks), and the pixel
# clock too when -ClockMHz is given.
$clock = if ($ClockMHz -gt 0) { [int]($ClockMHz * 100) } else { $native[0] + ($native[1] -shl 8) }   # units of 10 kHz
if ($clock -gt 32000) { throw 'Pixel clock above the 320 MHz the headset declares.' }
$hTot = $native[2] + (($native[4] -shr 4) -shl 8) + $native[3] + (($native[4] -band 0x0F) -shl 8)
# -HBlank: fewer blank pixels per line (stock 80) means more lines per second at the same clock.
$hFront = $native[8] + ((($native[11] -shr 6) -band 3) -shl 8); $hSync = $native[9] + ((($native[11] -shr 4) -band 3) -shl 8)
# -Width (experiment): active pixels per line. Shorter lines let more rows fit at the same clock.
$hBlankPixels = $hTot - 2160
if ($HBlank -gt 0) {
    if ($HBlank -le $hFront + $hSync) { throw "HBlank $HBlank leaves no back porch: front porch $hFront + sync $hSync." }
    $hBlankPixels = $HBlank
}
$hTot = $Width + $hBlankPixels
"Horizontal: active $Width, total $hTot, front porch $hFront, sync $hSync, back porch $($hBlankPixels - $hFront - $hSync)"
$vTotal = [int][math]::Round($clock * 10000 / ($hTot * $Hz))
# -Rows: picture rows sent (stock 1200, the most the panel takes per frame). The panel shows blank lines as a line in the view, so above 109 Hz use V total - 12.
# -Interlaced (experiment): each field carries half the rows; -Hz is then the field rate.
if ($Interlaced) { $Rows = [int]($Rows / 2) }
$vBlank = $vTotal - $Rows
# Least blanking: the front porch, 2 sync lines and 1 back porch line.
if ($vBlank -lt $FrontPorch + 3) { throw "$Hz Hz at $($clock / 100) MHz leaves $vBlank blank lines; front porch $FrontPorch needs $($FrontPorch + 3). Use a smaller -FrontPorch or a lower -Hz." }
$new = @($native)
$new[2] = $Width -band 0xFF
$new[3] = $hBlankPixels -band 0xFF
$new[4] = (($Width -shr 8) -shl 4) -bor ($hBlankPixels -shr 8)
$new[0] = $clock -band 0xFF
$new[1] = $clock -shr 8
$new[5] = $Rows -band 0xFF
$new[6] = $vBlank -band 0xFF
$new[7] = (($Rows -shr 8) -shl 4) -bor ($vBlank -shr 8)
# Vertical sync offset (front porch): low 4 bits in byte 10's high nibble, top 2 bits in byte 11 bits 3-2.
# -VSync (experiment): vertical sync lines (0 = keep stock 2).
$vs = if ($VSync -gt 0) { $VSync } else { $native[10] -band 0x0F }
$new[10] = (($FrontPorch -band 0x0F) -shl 4) -bor ($vs -band 0x0F)
$new[11] = ($native[11] -band 0xF3) -bor ((($FrontPorch -shr 4) -band 3) -shl 2) -bor (($vs -shr 4) -band 3)
if ($Interlaced) { $new[17] = $native[17] -bor 0x80; 'Interlaced: field rows ' + $Rows }
$sync = ($new[10] -band 0x0F) + (($new[11] -band 3) -shl 4)
"Vertical: front porch $FrontPorch, sync $sync, back porch $($vBlank - $FrontPorch - $sync) (stock 50 / 2 / 220)"

# New mode goes first (preferred). The stock 90 Hz mode replaces the serial-number
# text descriptor at offset 90, so it stays available as a fallback.
if ($fresh -and $e[93] -ne 0xFF) { throw 'Descriptor at offset 90 is not the serial-number text; layout unexpected.' }
for ($i = 0; $i -lt 18; $i++) { $e[54 + $i] = $new[$i]; $e[90 + $i] = $native[$i] }

# The range-limits descriptor (offset 108) declares 120 Hz as the highest refresh rate; 180 Hz was refused with it.
if ($e[111] -eq 0xFD -and $e[114] -lt $Hz) { $e[114] = [math]::Min(255, $Hz + 5); "Range limit raised to $($e[114]) Hz" }

$sum = 0; $e[0..126] | ForEach-Object { $sum += $_ }
$e[127] = (256 - ($sum % 256)) % 256

# Self-check before touching the registry.
$sum = 0; $e[0..127] | ForEach-Object { $sum += $_ }
$got = Get-Rate $e[54..71]
if ($sum % 256 -ne 0) { throw 'Checksum wrong.' }
if ([math]::Abs($got - $Hz) -gt 0.1) { throw "Built $got Hz, wanted $Hz." }
if ([math]::Abs((Get-Rate $e[90..107]) - 90) -gt 0.1) { throw 'Fallback 90 Hz mode damaged.' }
"Built: ${Width}x$Rows, V total $vTotal ($vBlank blank lines), {0:N2} Hz at {1} MHz. Fallback 90 Hz kept." -f $got, ($clock / 100)

if ($DryRun) { 'Dry run: nothing written.'; return }

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { throw 'Run this from an elevated PowerShell (Run as administrator).' }

New-Item $ovr -Force | Out-Null
Set-ItemProperty -Path $ovr -Name '0' -Type Binary -Value ([byte[]]$e[0..127])
if ($e.Length -eq 256) { Set-ItemProperty -Path $ovr -Name '1' -Type Binary -Value ([byte[]]$e[128..255]) }
'Override installed. Replug the headset or restart for it to load.'
