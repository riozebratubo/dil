<#
.SYNOPSIS
    W6's single instance and "open with", from outside: starts openprobe, starts it
    again with a file (the second must exit and hand the file to the first), and
    checks the file associations the first run registered and --unregister removes.

.EXAMPLE
    tools\windows\open-test.ps1
#>
# an openprobe anywhere (rdil's), instead of out\openprobe-win64's
param([string] $ExePath = '')
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$exe = if ($ExePath) { $ExePath } else { Join-Path $root 'out\openprobe-win64\openprobe.exe' }
if (-not (Test-Path $exe)) { throw 'build openprobe for Windows first' }
$data = Join-Path $env:LOCALAPPDATA 'openprobe'
$log = Join-Path $data 'logs\openprobe.log'
Remove-Item $log -ErrorAction SilentlyContinue
Remove-Item (Join-Path $data 'files\dil.settings') -ErrorAction SilentlyContinue
$ok = $true
function Check($cond, $pass, $fail) { if ($cond) { "PASS  $pass" } else { "FAIL  $fail"; $script:ok = $false } }

$file = Join-Path $env:TEMP 'note1.dilnote'
Set-Content $file 'x'
$first = Start-Process $exe -ArgumentList '--log' -PassThru
Start-Sleep -Milliseconds 1500
Check ((Test-Path 'HKCU:\Software\Classes\openprobe.dilnote\shell\open\command')) 'the first run registered the file type' 'the file type was not registered'
Check ($null -ne (Get-ItemProperty 'HKCU:\Software\Classes\.dilnote\OpenWithProgids' -ErrorAction SilentlyContinue).'openprobe.dilnote') '.dilnote lists the app under Open with' 'Open with does not list the app'

$second = Start-Process $exe -ArgumentList $file -PassThru
$exited = $second.WaitForExit(15000)
Check $exited 'the second launch exited' 'the second launch did not exit'
Start-Sleep -Milliseconds 800
$lines = Get-Content $log -ErrorAction SilentlyContinue
Check (@($lines | Select-String 'asked to open .*note1.dilnote').Count -eq 1) 'the first instance was asked to open the file' 'the first instance never heard of the file'
$count = @(Get-Process openprobe -ErrorAction SilentlyContinue).Count
Check ($count -eq 1) 'one window is running' "$count instances are running"
[void]$first.CloseMainWindow(); [void]$first.WaitForExit(5000); if (-not $first.HasExited) { $first.Kill() }

& $exe --unregister
Start-Sleep -Milliseconds 500
Check (-not (Test-Path 'HKCU:\Software\Classes\openprobe.dilnote')) '--unregister removed the file type' 'the file type is still registered'
if (-not $ok) { exit 1 }
