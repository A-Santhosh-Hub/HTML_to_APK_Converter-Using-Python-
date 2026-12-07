@echo off
setlocal
where python >nul 2>nul
if errorlevel 1 (
    echo Python 3.10 or later is required.
    if "%~1"=="" pause
    exit /b 1
)
python "%~dp0converter.py" %*
set "converter_status=%errorlevel%"
if "%~1"=="" pause
exit /b %converter_status%
