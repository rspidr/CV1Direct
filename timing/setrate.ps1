# Asks Windows to run the Rift (as a normal monitor) at 2160x1200 and the given refresh rate.
# Temporary: not saved, a restart or replug brings back the default.  .\setrate.ps1 95
param([int]$Hz = 90, [int]$Height = 1200)   # -Height 1180 for the 110 Hz reduced-row mode
if ($Hz -lt 60 -or $Hz -gt 165) { throw 'Hz must be between 60 and 165.' }
if ($Height -lt 600 -or $Height -gt 1200) { throw 'Height must be between 600 and 1200.' }
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class Rate {
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
  public struct DISPLAY_DEVICE { public int cb; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceString; public int StateFlags; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceID; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceKey; }
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
  public struct DEVMODE { [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName; public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra; public int dmFields; public int dmPositionX, dmPositionY; public int dmDisplayOrientation, dmDisplayFixedOutput; public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName; public short dmLogPixels; public int dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency, dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight; }
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool EnumDisplayDevices(string dev, uint i, ref DISPLAY_DEVICE dd, uint flags);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool EnumDisplaySettings(string dev, int mode, ref DEVMODE dm);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int ChangeDisplaySettingsEx(string dev, ref DEVMODE dm, IntPtr hwnd, int flags, IntPtr param);
}
"@
Add-Type -AssemblyName System.Windows.Forms
$name = $null
foreach ($s in [System.Windows.Forms.Screen]::AllScreens) {
    $m = New-Object Rate+DISPLAY_DEVICE; $m.cb = [Runtime.InteropServices.Marshal]::SizeOf($m)
    if ([Rate]::EnumDisplayDevices($s.DeviceName, 0, [ref]$m, 0) -and $m.DeviceID -match 'OVR') { $name = $s.DeviceName }
}
if (-not $name) { 'Rift is not a Windows monitor right now.'; exit 1 }
$dm = New-Object Rate+DEVMODE; $dm.dmSize = [Runtime.InteropServices.Marshal]::SizeOf($dm)
[void][Rate]::EnumDisplaySettings($name, -1, [ref]$dm)
"before: {0}x{1} at {2} Hz on {3}" -f $dm.dmPelsWidth, $dm.dmPelsHeight, $dm.dmDisplayFrequency, $name
$dm.dmPelsWidth = 2160; $dm.dmPelsHeight = $Height; $dm.dmDisplayFrequency = $Hz
$dm.dmFields = 0x80000 -bor 0x100000 -bor 0x400000   # width, height, frequency
$test = [Rate]::ChangeDisplaySettingsEx($name, [ref]$dm, [IntPtr]::Zero, 2, [IntPtr]::Zero)   # CDS_TEST
"test for $Hz Hz: result $test (0 = Windows accepts it, -2 = mode not offered)"
if ($test -ne 0) { exit 1 }
$r = [Rate]::ChangeDisplaySettingsEx($name, [ref]$dm, [IntPtr]::Zero, 0, [IntPtr]::Zero)
if ($r -ne 0) { throw "Windows rejected the display mode. ChangeDisplaySettingsEx returned $r." }
Start-Sleep -Seconds 2
[void][Rate]::EnumDisplaySettings($name, -1, [ref]$dm)
"apply result $r; now: {0}x{1} at {2} Hz" -f $dm.dmPelsWidth, $dm.dmPelsHeight, $dm.dmDisplayFrequency
