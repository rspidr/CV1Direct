@echo off
rem Installs the heightlift driver into SteamVR. The height is chosen in Addon.exe.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1"
pause
