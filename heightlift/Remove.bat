@echo off
rem Takes the heightlift driver out of SteamVR again.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" -Remove
pause
