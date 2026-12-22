# A script suite that fails on purpose, for checking dil-test.ps1's failure
# line, log tail and -Verbose re-run (make-probe-runner.py puts it in a copy of
# the runner). With -Quiet it fails (as the parallel run calls it); without it
# (the -Verbose re-run) it passes, as a suite that clashed with another would.
param([switch] $Quiet)
Write-Output 'fail-probe: some output'
Write-Output 'fail-probe: more output'
if ($Quiet) {
    Write-Output 'FAIL: the check this probe fails on purpose'
    Write-Output 'Totals: 2 passed, 1 failed'
    exit 1
}
Write-Output 'Totals: 3 passed, 0 failed'
exit 0
