# Builds Addon.exe (next to the driver folder) with the C# compiler that ships with Windows.
$ErrorActionPreference = 'Stop'
$csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
$out = Join-Path (Split-Path $PSScriptRoot) 'Nimbus.exe'
& $csc /nologo /optimize+ /target:winexe /win32icon:"$PSScriptRoot\nimbus.ico" /out:$out /r:System.Windows.Forms.dll /r:System.Drawing.dll "$PSScriptRoot\Addon.cs"
if ($LASTEXITCODE) { throw 'Build failed.' }
"Built $out ($([int]((Get-Item $out).Length / 1KB)) KB)"
