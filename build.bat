@echo off
:: Builds a DIL app given its folder: a path, relative to the current folder or full (the
:: folder holds the app's CMakeLists.txt). Nothing is looked up by name. A thin wrapper around
:: build.ps1 -- see its header for what the build does.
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
:: -LocalDil builds against this working tree's dil\ instead of the DIL version the app's
:: Manifest.json names.

setlocal
:: This script's own folder.
set "ROOT=%~dp0"

if "%~1"=="" call :usage & exit /b 1
if "%~1"=="/?" call :usage & exit /b 0
for %%h in (-h -help --help) do if /i "%~1"=="%%h" call :usage & exit /b 0

:: The options are the rest of the command line as it was typed: `shift` and %1 would split
:: -Features a,b at its comma.
set "APP=%~1"
set TOKEN=%1
set RAW=%*

if not exist "%APP%\CMakeLists.txt" (
    echo build.bat: "%APP%" is not an app folder ^(no CMakeLists.txt there^). Give the app's folder
    echo as a path, relative to the current folder or full. build.bat --help says more.
    exit /b 1
)
:: (with "\." so that a trailing backslash is dropped: before a quote it would escape it)
for %%p in ("%APP%\.") do set "PROJECT=%%~fp"

setlocal EnableDelayedExpansion
set "REST=!RAW:*%TOKEN%=!"
powershell -NoProfile -ExecutionPolicy Bypass -File "!ROOT!build.ps1" -Project "!PROJECT!" !REST!
exit /b %ERRORLEVEL%

:usage
echo Usage: build.bat ^<path\to\app^> [build.ps1 options...]
echo.
echo   the app's folder (it holds its CMakeLists.txt), relative to the current folder or full:
echo   samples\demo, ..\myapp, D:\work\myapp
echo.
echo   The options: powershell -Command "Get-Help '%ROOT%build.ps1' -Detailed"
exit /b 0
