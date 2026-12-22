@echo off
:: Builds a DIL app and installs + launches it on the attached device, given its
:: folder: a path, relative to the current folder or full (the folder holds the
:: app's CMakeLists.txt). Nothing is looked up by name. Thin wrapper around
:: build.ps1 -Install -- see build.ps1's own header for what the build/install
:: actually does.
::
:: Usage:
::   deploy.bat <path\to\app> [serial] [build.ps1 options...]
::
:: The second argument is taken as the target device's serial (as printed by
:: `adb devices`) when it doesn't look like an option -- i.e. it doesn't start
:: with "-". Needed only when more than one device/emulator is attached.
::
:: Examples:
::   deploy.bat samples\demo
::   deploy.bat samples\notes emulator-5554
::   deploy.bat D:\work\myapp -Abi armeabi-v7a

setlocal

:: This script's own folder, taken before any `shift` (shift moves %0 too).
set "ROOT=%~dp0"

if "%~1"=="" (
    echo Usage: deploy.bat ^<path\to\app^> [serial] [build.ps1 options...]
    echo.
    echo   the app's folder ^(it holds its CMakeLists.txt^), relative to the current
    echo   folder or full: samples\demo, ..\myapp, D:\work\myapp
    echo   serial is a device id from `adb devices`, e.g. emulator-5554
    exit /b 1
)

set "APP=%~1"
shift

set "SERIAL="
set "FIRST=%~1"
if not "%FIRST%"=="" if not "%FIRST:~0,1%"=="-" (
    set "SERIAL=%FIRST%"
    shift
)

set "REST="
:collect
if "%~1"=="" goto donecollect
set "REST=%REST% %1"
shift
goto collect
:donecollect

if not exist "%APP%\CMakeLists.txt" (
    echo deploy.bat: "%APP%" is not an app folder ^(no CMakeLists.txt there^). Give the app's
    echo folder as a path, relative to the current folder or full.
    exit /b 1
)
for %%p in ("%APP%") do set "PROJECT=%%~fp"

if defined SERIAL (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%build.ps1" -Project "%PROJECT%" -Install -Serial "%SERIAL%" %REST%
) else (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%build.ps1" -Project "%PROJECT%" -Install %REST%
)
exit /b %ERRORLEVEL%
