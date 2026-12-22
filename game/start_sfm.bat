@echo off
rem The same as double-clicking the exe. Options added here are passed on, for example -w 1280 -h 720
cd /d "%~dp0"
start "" "%~dp0mod_sfm_win64.exe" %*
