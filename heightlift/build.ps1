# Builds driver_cv1-touch-controllers.dll into driver\cv1-touch-controllers\bin\win64 with MSVC. SteamVR must be closed.
# Usage: .\build.ps1 -OpenVR <path to the openvr repo>
param([string]$OpenVR = "$env:TEMP\openvr-src")
$ErrorActionPreference = 'Stop'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No Visual Studio install with C++ tools found.' }
if (-not (Test-Path "$OpenVR\headers\openvr_driver.h")) { throw "openvr_driver.h not found under $OpenVR" }

$out = "$PSScriptRoot\driver\cv1-touch-controllers\bin\win64"
$obj = "$PSScriptRoot\obj"
New-Item -ItemType Directory -Force $out, $obj | Out-Null
$cl = "cl /nologo /LD /EHsc /std:c++17 /O2 /MD /I`"$OpenVR\headers`" /Fo`"$obj\\`" /Fe`"$out\driver_cv1-touch-controllers.dll`" `"$PSScriptRoot\src\driver.cpp`""
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && $cl"
if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }
"Built $out\driver_cv1-touch-controllers.dll"
