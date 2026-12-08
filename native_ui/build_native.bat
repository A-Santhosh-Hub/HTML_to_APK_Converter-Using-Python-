@echo off
setlocal enabledelayedexpansion

set "SCRIPT_DIR=%~dp0"
set "ROOT_DIR=%SCRIPT_DIR%.."
set "BUILD_DIR=%SCRIPT_DIR%build"
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCVARS="

if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
    )
)

if not defined VCVARS (
    for %%V in (18 2022 2019) do (
        for %%E in (Community Professional Enterprise BuildTools) do (
            if exist "%ProgramFiles%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" (
                set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat"
            )
            if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" (
                set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat"
            )
        )
    )
)

if not defined VCVARS (
    echo Visual Studio C++ x64 build tools ^(vcvars64.bat^) were not found.
    exit /b 1
)

call "%VCVARS%" >nul
if errorlevel 1 exit /b 1

rc /nologo /fo "%BUILD_DIR%\app.res" "%SCRIPT_DIR%res\app.rc"
if errorlevel 1 exit /b 1

cl /nologo /std:c++20 /O2 /MT /EHsc /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN ^
    /Fo"%BUILD_DIR%\\" /Fe"%ROOT_DIR%\HtmlToApkBuilder.exe" ^
    "%SCRIPT_DIR%src\main.cpp" ^
    "%SCRIPT_DIR%src\theme.cpp" ^
    "%SCRIPT_DIR%src\backend.cpp" ^
    "%SCRIPT_DIR%src\native_engine.cpp" ^
    "%SCRIPT_DIR%src\dialogs.cpp" ^
    "%SCRIPT_DIR%src\app_window.cpp" ^
    "%BUILD_DIR%\app.res" ^
    /link /SUBSYSTEM:WINDOWS d2d1.lib dwrite.lib windowscodecs.lib dwmapi.lib comctl32.lib comdlg32.lib shell32.lib ole32.lib advapi32.lib winhttp.lib bcrypt.lib user32.lib gdi32.lib
if errorlevel 1 exit /b 1

echo Built %ROOT_DIR%\HtmlToApkBuilder.exe
exit /b 0
