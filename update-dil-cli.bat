@echo off
:: Builds the dil command-line tool (dil\cli) and puts it here, as dil.exe.
:: Thin wrapper around update-dil-cli.ps1; options are passed through.
::
:: Usage:
::   update-dil-cli.bat [-Clean]
::
:: On Linux and macOS: ./update-dil-cli.sh

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0update-dil-cli.ps1" %*
exit /b %ERRORLEVEL%
