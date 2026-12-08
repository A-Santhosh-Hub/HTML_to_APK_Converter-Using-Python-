@echo off
setlocal
if "%~1"=="" (
    if exist "%~dp0HtmlToApkBuilder.exe" (
        start "" "%~dp0HtmlToApkBuilder.exe"
        exit /b 0
    )
    where pythonw >nul 2>nul
    if errorlevel 1 (
        echo Windows desktop mode needs HtmlToApkBuilder.exe or Python 3.10+ with Tkinter installed.
        pause
        exit /b 1
    )
    start "" pythonw "%~dp0desktop.py"
    exit /b 0
)
where python >nul 2>nul
if errorlevel 1 (
    echo Python 3.10 or later is required.
    exit /b 1
)
python "%~dp0converter.py" %*
exit /b %errorlevel%
