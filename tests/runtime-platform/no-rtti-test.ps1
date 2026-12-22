<#
.SYNOPSIS
    No dynamic_cast or typeid in the code apps are built from, for tests\dil-test.ps1.

.DESCRIPTION
    Apps compile the runtime, controls and modules with /GR- (dil/cmake/dil_windows.cmake) and
    -fno-rtti, but the script suites build with cl's default RTTI on, so a dynamic_cast passes every
    dtest and then throws __non_rtti_object in the real app. 2026-11-15: pager_size_pages()'s
    dynamic_cast<BoxLayout*> made an app crash on its first frame (any SwipeView).

    Scans every .h/.cpp/.mm/.inc/.dil under dil\ except the host tools and test code built with
    RTTI (compiler, preview, test, debugger, tools, convert, third_party), with // and /* */
    comments and string literals left out. Builds nothing.

.EXAMPLE
    .\tests\runtime-platform\no-rtti-test.ps1
#>
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$dil  = Join-Path $repo 'dil'
$skip = @('compiler', 'preview', 'test', 'debugger', 'tools', 'convert', 'third_party', 'chats')

function Remove-Comments([string] $s)
{
    # Strings first, so a "//" inside one is not taken for a comment; then the comments.
    $s = [regex]::Replace($s, '"(?:\\.|[^"\\\r\n])*"', '""')
    $s = [regex]::Replace($s, '/\*.*?\*/', ' ', 'Singleline')
    return [regex]::Replace($s, '//[^\r\n]*', '')
}

$bad = @()
$n = 0
$files = Get-ChildItem $dil -Recurse -File -Include *.h, *.cpp, *.mm, *.inc, *.dil |
    Where-Object { $skip -notcontains ($_.FullName.Substring($dil.Length + 1) -split '[\\/]')[0] }
foreach ($f in $files)
{
    ++$n
    $lines = (Remove-Comments ([IO.File]::ReadAllText($f.FullName))) -split "`n"
    for ($i = 0; $i -lt $lines.Count; ++$i)
    {
        if ($lines[$i] -match '\bdynamic_cast\s*<|\btypeid\s*\(')
        {
            $bad += '{0}:{1}: {2}' -f $f.FullName.Substring($repo.Length + 1), ($i + 1), $lines[$i].Trim()
        }
    }
}

# The check itself: a planted use is found, one in a comment or a string is not.
$probe = Remove-Comments "// dynamic_cast<A*>(p)`nconst char* s = `"typeid(x)`";`n/* typeid(y) */ int k = 0;"
if ($probe -match '\bdynamic_cast\s*<|\btypeid\s*\(') { Write-Host 'FAIL: comment/string stripping'; exit 1 }
if ((Remove-Comments "auto* b = dynamic_cast<B*>(a); // x") -notmatch '\bdynamic_cast\s*<') { Write-Host 'FAIL: planted use not found'; exit 1 }

if ($bad.Count)
{
    Write-Host "FAIL: RTTI in code apps build with /GR- ($($bad.Count)):"
    $bad | ForEach-Object { Write-Host "  $_" }
    exit 1
}
if (-not $Quiet) { Write-Host "PASS: no dynamic_cast/typeid in $n files" }
exit 0
