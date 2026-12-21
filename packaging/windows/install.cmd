@echo off
rem Installs Kairos: double-click this file. It asks for administrator rights.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" -Pause
