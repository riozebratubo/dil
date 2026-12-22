<#
.SYNOPSIS
    Compiles every example in the beginners' guides (docs/beginners/) and in
    the C++ for DIL guide (docs/CPP_FOR_DIL.md).

.DESCRIPTION
    A thin wrapper over tests\runtime-platform\doc-examples.ps1, which does the
    work: every ```dil block is compiled by dilc (and the C++ it
    writes syntax-checked with the NDK's clang), every ```cpp checked block is
    syntax-checked on its own, and every ```req block is compiled. A block
    marked `fragment` is skipped. See that script's header for the rules.

    Needs dilc built (build\dilc\bin\dilc.exe) and an NDK for the C++ checks.

.EXAMPLE
    .\tests\guide-beginners\beginners-docs-test.ps1
    .\tests\guide-beginners\beginners-docs-test.ps1 -Quiet
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$docs = @(Get-ChildItem (Join-Path $root 'docs\beginners') -Filter '*.md' |
          Sort-Object Name | ForEach-Object { "docs\beginners\$($_.Name)" })
$docs += 'docs\CPP_FOR_DIL.md'
& (Join-Path $root 'tests\runtime-platform\doc-examples.ps1') -Docs $docs -Quiet:$Quiet
exit $LASTEXITCODE
