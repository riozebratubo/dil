<#
.SYNOPSIS
    dilc --lsp against hostile and edge input (compiler-1018-p2\tool_lsp_edge.py):
    exit without shutdown, malformed JSON, positions past the text and past
    int's range, completion inside unterminated constructs, range-shaped
    changes. For tests\dil-test.ps1; uses build\dilc\bin\dilc.exe.

.DESCRIPTION
    The probe writes its cases and log beside itself, so it runs from a copy
    under build\lsp-edge and the tracked folder stays as it is.

.EXAMPLE
    .\tests\regress\lsp-edge-test.ps1
#>
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$src  = Join-Path $PSScriptRoot 'compiler-1018-p2'
$work = Join-Path $root 'build\lsp-edge'
New-Item -ItemType Directory -Force -Path $work | Out-Null
foreach ($f in 'tool_lsp_edge.py', 'tool_lsp_lib.py') { Copy-Item (Join-Path $src $f) $work -Force }
if (-not $env:DILC_EXE) { $env:DILC_EXE = Join-Path $root 'build\dilc\bin\dilc.exe' }

$out = & python -B (Join-Path $work 'tool_lsp_edge.py') 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE
if ($code -ne 0) { $out | Where-Object { $_ -match '^FAIL|checks' } | Write-Host }
elseif (-not $Quiet) { $out | Write-Host }
exit $code
