@echo off
:: Builds a DIL app given its folder: a path, relative to the current folder or
:: full (the folder holds the app's CMakeLists.txt). Nothing is looked up by name.
:: Thin wrapper around build.ps1 -- see build.ps1's own header for what the build
:: actually does.
::
:: Usage:
::   build.bat <path\to\app> [build.ps1 options...]
::
:: Examples:
::   build.bat samples\demo
::   build.bat samples\notes -Install
::   build.bat ..\myapp -Clean
::   build.bat D:\work\myapp -Platform windows -LocalDil
::
:: -LocalDil builds against this working tree's dil\ instead of the DIL
:: version the app's Manifest.json names.

setlocal

:: This script's own folder, taken before any `shift`: shift moves %0 too, so
:: %~dp0 after the loop below is the folder of the last argument shifted into
:: %0 -- which re-ran another folder's build.ps1 when the app was given as a path.
set "ROOT=%~dp0"

if "%~1"=="" (
    echo Usage: build.bat ^<path\to\app^> [build.ps1 options...]
    echo.
    echo   the app's folder ^(it holds its CMakeLists.txt^), relative to the current
    echo   folder or full: samples\demo, ..\myapp, D:\work\myapp
    exit /b 1
)

set "APP=%~1"
shift

set "REST="
:collect
if "%~1"=="" goto donecollect
set "REST=%REST% %1"
shift
goto collect
:donecollect

if not exist "%APP%\CMakeLists.txt" (
    echo build.bat: "%APP%" is not an app folder ^(no CMakeLists.txt there^). Give the app's
    echo folder as a path, relative to the current folder or full.
    exit /b 1
)
for %%p in ("%APP%") do set "PROJECT=%%~fp"

powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%build.ps1" -Project "%PROJECT%" %REST%
exit /b %ERRORLEVEL%
