# Builds and runs handvel.exe: compares the hand speed and spin SteamVR reports with what the
# controllers' positions really do. SteamVR must be running on cv1direct.
# Hold both controllers and keep making throwing motions for the 15 seconds it runs.
# Results are printed and saved to handvel_log.txt in this folder.
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$openvr = "$env:TEMP\openvr-src"
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No Visual Studio install with C++ tools found.' }
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /EHsc /O2 /I`"$openvr\headers`" /Fo`"$env:TEMP\\`" handvel.cpp `"$openvr\lib\win64\openvr_api.lib`""
if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }
.\handvel.exe
