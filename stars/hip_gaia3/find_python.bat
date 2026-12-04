@echo off
rem Locate a Python interpreter for the cross-id conversion scripts.
rem Sets PY to the command to invoke: a quoted path, or a launcher command.
rem
rem Search order:
rem   1. STELLARIUM_PYTHON environment variable
rem   2. PYTHON environment variable
rem   3. python_path.txt next to this script (first non-comment, non-empty line)
rem   4. python on PATH
rem   5. common install locations (WorkBuddy managed / CPython / Anaconda)
rem   6. py launcher (py -3)
rem
rem Called by the .bat launchers. Deliberately no setlocal here: PY must
rem stay visible to the caller.

set "PY="
if defined STELLARIUM_PYTHON if exist "%STELLARIUM_PYTHON%" set PY="%STELLARIUM_PYTHON%"
if not defined PY if defined PYTHON if exist "%PYTHON%" set PY="%PYTHON%"
if not defined PY if exist "%~dp0python_path.txt" (
    for /f "usebackq eol=# delims=" %%L in ("%~dp0python_path.txt") do (
        if not defined PY if exist "%%~L" set PY="%%~L"
    )
)
if not defined PY (
    where python >nul 2>&1 && set PY=python
)
if not defined PY (
    for /d %%D in ("%USERPROFILE%\.workbuddy\binaries\python\versions\*") do (
        if not defined PY if exist "%%D\python.exe" set PY="%%D\python.exe"
    )
)
if not defined PY (
    for /d %%D in ("%LOCALAPPDATA%\Programs\Python\Python*") do (
        if not defined PY if exist "%%D\python.exe" set PY="%%D\python.exe"
    )
)
if not defined PY (
    if exist "%USERPROFILE%\anaconda3\python.exe" set PY="%USERPROFILE%\anaconda3\python.exe"
)
if not defined PY (
    where py >nul 2>&1 && set PY=py -3
)
exit /b 0
