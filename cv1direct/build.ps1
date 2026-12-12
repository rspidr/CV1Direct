# Builds driver_cv1-bindings.dll into driver\cv1-bindings\bin\win64 with MSVC.
# Usage: .\build.ps1 -OpenVR <path to the openvr repo>
param([string]$OpenVR = "$env:TEMP\openvr-src")
$ErrorActionPreference = 'Stop'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No Visual Studio install with C++ tools found.' }
if (-not (Test-Path "$OpenVR\headers\openvr_driver.h")) { throw "openvr_driver.h not found under $OpenVR" }

$out = "$PSScriptRoot\driver\cv1-bindings\bin\win64"
$obj = "$PSScriptRoot\obj"
New-Item -ItemType Directory -Force $out, $obj | Out-Null

# vcvars64 sets up the compiler environment; a driver needs only the OpenVR header, no import library.
# The finger skeleton uses Valve's sample hand model straight from the OpenVR repo.
$hand = "$OpenVR\samples\drivers\drivers\handskeletonsimulation\src"
if (-not (Test-Path "$hand\hand_simulation.cpp")) { throw "hand_simulation.cpp not found under $hand" }
$cl = "cl /nologo /LD /EHsc /std:c++17 /O2 /MD /I`"$OpenVR\headers`" /I`"$hand`" /I`"$PSScriptRoot\src`" /Fo`"$obj\\`" /Fe`"$out\driver_cv1-bindings.dll`" `"$PSScriptRoot\src\*.cpp`" `"$hand\hand_simulation.cpp`""
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && $cl"
if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }
"Built $out\driver_cv1-bindings.dll"
