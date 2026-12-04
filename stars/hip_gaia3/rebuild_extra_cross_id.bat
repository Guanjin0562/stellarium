@echo off
setlocal
set "PY=C:\Users\mhymy\.workbuddy\binaries\python\versions\3.13.12\python.exe"
if not exist "%PY%" set "PY=python"
"%PY%" "%~dp0rebuild_extra_cross_id.py" --sort %*
if errorlevel 1 pause
