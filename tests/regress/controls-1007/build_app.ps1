<#
.SYNOPSIS
    Builds one app with build.ps1 for one platform, logs the whole output to
    build\app-builds-1007\<name>-<platform>.log and prints one result line --
    the controls pass-6 app check (2026-10-07), one app per call so each runs
    in the foreground.

.EXAMPLE
    .\tests\regress\controls-1007\build_app.ps1 -Project an app's files -Platform windows
    .\tests\regress\controls-1007\build_app.ps1 -Project an app's files -Variant standalone -Platform android
#>
param(
    [Parameter(Mandatory)] [string] $Project,
    [ValidateSet('android', 'windows')] [string] $Platform = 'android',
    [string] $Variant = ''
)

$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$logs = Join-Path $root 'build\app-builds-1007'
New-Item -ItemType Directory -Force -Path $logs | Out-Null
$name = (Split-Path -Leaf $Project) + ($(if ($Variant) { "-$Variant" } else { '' }))
$log  = Join-Path $logs "$name-$Platform.log"

$args = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $root 'build.ps1'),
          '-Project', (Join-Path $root $Project), '-Platform', $Platform)
if ($Variant) { $args += @('-Variant', $Variant) }

$t = [Diagnostics.Stopwatch]::StartNew()
& powershell @args *> $log
$code = $LASTEXITCODE
$t.Stop()

$secs = [int]$t.Elapsed.TotalSeconds
if ($code -eq 0) {
    "OK    $name ($Platform) in ${secs}s"
} else {
    "FAIL  $name ($Platform) exit $code in ${secs}s -- $log"
    Get-Content $log | Select-String -Pattern 'error|FAILED|Exception' | Select-Object -First 15 | ForEach-Object { "      $_" }
}
