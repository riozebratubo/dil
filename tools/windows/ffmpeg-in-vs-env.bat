@echo off
rem Builds dil::video's FFmpeg the way an app's configure does: inside Visual
rem Studio's environment (vcvars64), as build-windows.ps1 runs it. Checks that
rem fetch_ffmpeg.cmake keeps VS's compilers out of the MSYS2 build.
rem   tools\windows\ffmpeg-in-vs-env.bat [DIL_FFMPEG_DIR]
set "VS=C:\Program Files\Microsoft Visual Studio\18\Community"
set "DIR=%~1"
if "%DIR%"=="" set "DIR=C:/DIL/1.0.0.1/dil/third_party/ffmpeg"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
"%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -DDIL_FFMPEG_DIR=%DIR% -P "%~dp0..\..\dil\video\fetch_ffmpeg.cmake"
