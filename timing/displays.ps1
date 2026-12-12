# Lists every display Windows knows, its monitor, desktop position, current mode and all refresh
# rates it offers at 2160x1200. Read-only.
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class Disp {
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
  public struct DISPLAY_DEVICE { public int cb; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceString; public int StateFlags; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceID; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceKey; }
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
  public struct DEVMODE { [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName; public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra; public int dmFields; public int dmPositionX, dmPositionY; public int dmDisplayOrientation, dmDisplayFixedOutput; public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName; public short dmLogPixels; public int dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency, dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight; }
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool EnumDisplayDevices(string dev, uint i, ref DISPLAY_DEVICE dd, uint flags);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool EnumDisplaySettings(string dev, int mode, ref DEVMODE dm);
}
"@
$found = $false
Add-Type -AssemblyName System.Windows.Forms
foreach ($s in [System.Windows.Forms.Screen]::AllScreens) {
    $name = $s.DeviceName
    $m = New-Object Disp+DISPLAY_DEVICE; $m.cb = [Runtime.InteropServices.Marshal]::SizeOf($m)
    $id = if ([Disp]::EnumDisplayDevices($name, 0, [ref]$m, 0)) { $m.DeviceID } else { '?' }
    $dm = New-Object Disp+DEVMODE; $dm.dmSize = [Runtime.InteropServices.Marshal]::SizeOf($dm)
    $cur = if ([Disp]::EnumDisplaySettings($name, -1, [ref]$dm)) { "{0}x{1}@{2}" -f $dm.dmPelsWidth, $dm.dmPelsHeight, $dm.dmDisplayFrequency } else { '?' }
    $rates = @{}
    for ($k = 0; [Disp]::EnumDisplaySettings($name, $k, [ref]$dm); $k++) { if ($dm.dmPelsWidth -eq 2160 -and $dm.dmPelsHeight -eq 1200) { $rates[$dm.dmDisplayFrequency] = 1 } }
    $rift = $id -match 'OVR'
    if ($rift) { $found = $true }
    "{0} [{1}] at ({2},{3}) current {4}; 2160x1200 rates: {5}{6}" -f $name, $id, $s.Bounds.X, $s.Bounds.Y, $cur, (($rates.Keys | Sort-Object) -join ' '), $(if ($rift) { '   <-- RIFT' })
}
if (-not $found) { 'Rift is not visible to Windows as a monitor.' }
