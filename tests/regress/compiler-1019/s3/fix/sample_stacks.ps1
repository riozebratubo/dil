# Poor man's profiler (s3 fix round): starts dilc --check (or a full emit with
# -Emit) on a big input, then attaches cdb a few times and prints every
# thread's stack (the work runs on dilc's big-stack thread, not thread 0).
#   pwsh -File tests/regress/compiler-1019/s3/fix/sample_stacks.ps1 -In build\fix1019-s3\sibperf\sib16000.dil
# The dilc must be built with /Zi /DEBUG (build\fix1019-s3\build.bat is).
param(
    [string] $Dilc = 'build\fix1019-s3\dilc.exe',
    [string] $In = 'build\fix1019-s3\sibperf\sib16000.dil',
    [int] $Samples = 4,
    [int] $DelayMs = 1500,
    [switch] $Emit
)
$cdb = 'C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe'
$outDir = 'build\fix1019-s3\sibperf\outS'
$args2 = if ($Emit) { @($In, '-o', $outDir) } else { @('--check', $In) }
$args2 += @('--controls', 'dil\controls', '--style', 'material')
$p = Start-Process -FilePath $Dilc -ArgumentList $args2 -PassThru -NoNewWindow
for ($i = 0; $i -lt $Samples; $i++) {
    Start-Sleep -Milliseconds $DelayMs
    if ($p.HasExited) { break }
    "---- sample $i"
    & $cdb -pv -p $p.Id -c '~*k 30; qd' 2>&1 | Select-String -Pattern 'dilc!' | Select-Object -First 80 | ForEach-Object { $_.Line }
}
if (-not $p.HasExited) { $p.Kill() }
