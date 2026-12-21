@echo off
rem On Windows the launcher needs to be told which mod to run.
cd /d "%~dp0"
start "" "%~dp0mod_sfm_win64.exe" -game "%~dp0mod_sfm" -windowed -w 1600 -h 900 -novid +sv_cheats 1 %*
