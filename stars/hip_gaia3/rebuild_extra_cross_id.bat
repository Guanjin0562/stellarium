@echo off
setlocal
call "%~dp0find_python.bat"
if not defined PY (
    echo [ERROR] Python interpreter not found. >&2
    echo Configure it in one of these ways: >&2
    echo   1. Set STELLARIUM_PYTHON to your python.exe path >&2
    echo   2. Put the path into python_path.txt next to this script >&2
    echo   3. Make sure python or py is on PATH >&2
    pause
    exit /b 1
)
call %PY% "%~dp0rebuild_extra_cross_id.py" --sort %*
if errorlevel 1 pause
