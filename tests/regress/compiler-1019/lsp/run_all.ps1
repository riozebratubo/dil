# run_all.ps1 -- runs every dilc --lsp review probe (compiler review 2026-10-19,
# area `lsp`) against build\dilc-host\dilc.exe (or $env:DILC_EXE), one after
# the other so the timing probes are not skewed. Outputs and logs go under
# build\compiler-1019\lsp\. A FAIL line is a finding the probe confirmed (the
# checks are written as the behaviour an editor would expect).
#
#   powershell -ExecutionPolicy Bypass -File tests\regress\compiler-1019\lsp\run_all.ps1
param([string]$Dilc = "")

$ErrorActionPreference = "Continue"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Resolve-Path (Join-Path $here "..\..\..\..")
if ($Dilc) { $env:DILC_EXE = $Dilc }
$out = Join-Path $root "build\compiler-1019\lsp"
New-Item -ItemType Directory -Force $out | Out-Null

$probes = @(
    "probe_cmake_keywords.py",
    "probe_framing.py",
    "probe_docsync.py",
    "probe_overlay_paths.py",
    "probe_completion.py",
    "probe_completion_debug.py",
    "probe_classify.py",
    "probe_symbols_hover.py",
    "probe_format_shutdown.py",
    "probe_wsym_root.py",
    "probe_diag_apps.py",
    "probe_resources.py",
    "probe_fix1020.py"          # fix round 2026-10-20: the improvements and L-5/L-20
)
$summary = @()
foreach ($p in $probes) {
    Write-Host "=== $p"
    $log = Join-Path $out ($p -replace "\.py$", ".stdout.txt")
    & python -I (Join-Path $here $p) 2>&1 | Tee-Object -FilePath $log
    $summary += "$p -> exit $LASTEXITCODE"
}
# L-2's table test (fix round 2026-10-20): the server's dil_app() keyword
# tables against the build's own lists.
Write-Host "=== fix\check_keyword_table.py"
& python -I (Join-Path $here "fix\check_keyword_table.py") 2>&1 | Tee-Object -FilePath (Join-Path $out "check_keyword_table.stdout.txt")
$summary += "fix\check_keyword_table.py -> exit $LASTEXITCODE"
Write-Host ""
Write-Host "---- summary ----"
$summary | ForEach-Object { Write-Host $_ }
$summary | Set-Content (Join-Path $out "run_all.summary.txt")
