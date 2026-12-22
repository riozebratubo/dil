<#
.SYNOPSIS
    Compiles every DIL example in dil/README.md (and README.md) with the dilc
    the last build made, and syntax-checks the C++ it writes.

.DESCRIPTION
    A ```dil block is an example, and must compile. One that is only
    part of a screen on purpose -- it names ids declared elsewhere, or stands
    for a shape rather than a program -- says so in its fence: ```dil fragment.
    GitHub takes the first word for the highlighting, so the page looks the same.

    A ```cpp block is checked the other way round: it is left alone unless its
    fence asks for it, ```cpp checked, since most of them are a few lines out
    of a host or a generated file rather than a program. One that does ask is
    compiled on its own with the NDK's clang (-fsyntax-only), after
    tests/net-core/doc_cpp_preamble.h -- which supplies dil::net, dil::json and
    a stand-in generated screen -- and after any #include lines the block
    carries, which are hoisted out of it first. A block that declares nothing
    at file scope is wrapped in a function, so a run of statements is a legal
    example.

    A ```req block is a .req file: compiled by dilc and the C++ it writes
    syntax-checked. A ```dil block whose fence says `requests` (```dil requests)
    is compiled with --requests naming the last ```req block above it in the
    same file, so a Request element in it is checked against that block.

    A block that declares its own component (`Name : Base {`), or a struct, an
    enum, a global or an import, is compiled as it is. Anything else is the
    inside of a component and is compiled wrapped in one:

        DocExample : Item {
            <the block>
        }

    The C++ dilc writes for each is then syntax-checked with the NDK's clang
    for arm64 (-fsyntax-only -Wall -Wextra: nothing is produced); a clang
    warning counts as a failure, as it does in the case runners.

    Generated files go to build\doc-examples\. Builds nothing: dilc must exist.

.EXAMPLE
    .\tests\runtime-platform\doc-examples.ps1
    .\tests\runtime-platform\doc-examples.ps1 -Quiet
    .\tests\runtime-platform\doc-examples.ps1 -Line 1180     # only the block at that line
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\dilc\bin\dilc.exe',
    [string[]] $Docs = @('dil\README.md', 'README.md'),
    [int] $Line = 0,
    [switch] $NoSyntaxCheck,
    [switch] $Quiet
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$dilc = Join-Path $root $Dilc
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }

$out = Join-Path $root 'build\doc-examples'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Force $out | Out-Null
$controls = Join-Path $root 'dil\controls'

# dilc reads a picture an example names with a literal, and a file it imports,
# relative to the .dil. The examples name the demo's pictures and import its
# small components, so those are put beside them.
Copy-Item (Join-Path $root 'samples\demo\images') (Join-Path $out 'images') -Recurse
# ...and the icons sample's SVGs, which the vector-icon example names.
Copy-Item (Join-Path $root 'samples\icons\icons') (Join-Path $out 'icons') -Recurse
foreach ($f in 'stat_card.dil', 'note_card.dil') {
    Copy-Item (Join-Path $root "samples\demo\$f") $out
    # ...and generated, since an example that imports one includes its header.
    & $dilc (Join-Path $out $f) -o $out --controls $controls --style material | Out-Null
    if ($LASTEXITCODE) { throw "dilc failed on samples\demo\$f" }
}

$clang = $null
if (-not $NoSyntaxCheck) {
    $sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
           elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
           else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
    $ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory |
           Sort-Object { [version]$_.Name } | Select-Object -Last 1
    $clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'
    # Every control, generated beside the examples: one that writes Button { }
    # gets button.dil.h included for it.
    & (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $out
    # ...and the opt-in elements the docs show (Audio, SoundEffect: AUDIO;
    # Inbound: LINKS/SHARE_IN; SystemTrayIcon: SYSTEM_TRAY), which every
    # example is compiled as if the app had asked for.
    foreach ($f in @(Get-ChildItem (Join-Path $controls 'audio') -Filter *.dil) +
                   @(Get-ChildItem (Join-Path $controls 'inbound') -Filter *.dil) +
                   @(Get-ChildItem (Join-Path $controls 'tray') -Filter *.dil)) {
        & $dilc $f.FullName -o $out --controls $controls --style material --module audio --module inbound --module tray --module dynamic | Out-Null
        if ($LASTEXITCODE) { throw "dilc failed on controlsudio\$($f.Name)" }
    }
}

# ---------------------------------------------------------------------------
# The examples
# ---------------------------------------------------------------------------

$examples = @()
foreach ($doc in $Docs) {
    $path  = Join-Path $root $doc
    $lines = Get-Content $path -Encoding UTF8
    $in    = $false
    $take  = $false
    $start = 0
    $body  = @()
    $lastReq = $null   # the line of the last ```req block, for ```dil requests
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $l = $lines[$i]
        if (-not $in -and $l -match '^```(\S*)\s*(.*)$') {
            $in    = $true
            $lang  = $Matches[1]
            $info  = $Matches[2]
            $take  = ($lang -eq 'dil') -and ($info -notmatch '\bfragment\b')
            $kind  = 'dil'
            if ($lang -eq 'cpp' -and $info -match '\bchecked\b') {
                $take = $true
                $kind = 'cpp'
            }
            if ($lang -eq 'req' -and $info -notmatch '\bfragment\b') {
                $take = $true
                $kind = 'req'
            }
            $uses = if ($info -match '\brequests\b') { $lastReq } else { $null }
            $start = $i + 1
            $body  = @()
            continue
        }
        if ($in -and $l -match '^```\s*$') {
            $in = $false
            if ($take -and $kind -eq 'req') { $lastReq = $start }
            # A .req block is always written out: a later ```dil requests may
            # name it even when -Line asks for that block alone.
            if ($take -and (-not $Line -or $Line -eq $start -or $kind -eq 'req')) {
                $examples += [pscustomobject]@{ Doc = $doc; Line = $start; Body = $body; Kind = $kind; Uses = $uses }
            }
            continue
        }
        if ($in) { $body += $l }
    }
}

# Whether a block is a file of its own, or the inside of a component.
function Test-WholeFile([string[]] $body) {
    foreach ($l in $body) {
        if ($l -match '^[A-Z]\w*\s*:\s*[A-Z]\w*\s*\{' -or
            $l -match '^(struct|enum|global|import|native)\b') { return $true }
    }
    return $false
}

function Test-Syntax([string] $cpp) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
                -fno-exceptions -fno-rtti -Wall -Wextra `
                "-I$root" "-I$out" "-I$(Join-Path $root 'samples\demo')" `
                "-I$(Join-Path $root 'tests\net-core')" `
                $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    # Worked out first: in PowerShell `,` binds tighter than -and, so writing
    # this inside the array below would return one boolean and lose $diag.
    $clean = ($code -eq 0) -and ($diag -eq '')
    return @($clean, $diag)
}

# A C++ example: this preamble, the block's own includes hoisted above
# everything, and the rest either as it stands or inside a function.
function Write-CppExample([string[]] $body, [string] $path) {
    $includes = @()
    $rest     = @()
    foreach ($l in $body) {
        if ($l -match '^\s*#include\b') { $includes += $l.Trim() } else { $rest += $l }
    }
    # A block is a file of its own when something in it can only be written at
    # file scope: a definition keyword at column 0, or a function head there --
    # a declarator with no ';' after it. Anything else is a run of statements
    # and is wrapped, which is where `dil::net::get(...)` on its own belongs.
    # An `if` whose brace happens to sit at column 0 is not a definition, which
    # is why the brace itself does not count. DIL's own file-scope macros
    # (DIL_TEST, DIL_TASK) have no return type for the second pattern to see.
    $declares = $false
    foreach ($l in $rest) {
        if ($l -match '^(namespace|struct|class|enum|union|template|using|typedef|extern|static|inline|constexpr|void|int|bool|float|double|char|unsigned|#define|DIL_TEST|DIL_TASK)\b' -or
            $l -match '^[A-Za-z_][\w:<>,&*\s]*\b\w+\s*\([^;{]*\)\s*(const\s*)?$') {
            $declares = $true
            break
        }
    }
    $text = @('#include "doc_cpp_preamble.h"', '') + $includes
    if ($includes.Count) { $text += '' }
    if ($declares) { $text += $rest }
    else           { $text += @('void doc_example()', '{') + $rest + '}' }
    Set-Content -Path $path -Value ($text -join "`n") -Encoding UTF8
}

$failed = 0
$n = 0
foreach ($ex in $examples) {
    $n++
    $tag  = ($ex.Doc -replace '[\\/.]', '_') + "_$($ex.Line)"

    if ($ex.Kind -eq 'cpp') {
        $cpp = Join-Path $out "$tag.cpp"
        Write-CppExample $ex.Body $cpp
        $where = "$($ex.Doc):$($ex.Line)"
        if (-not $clang) {
            if (-not $Quiet) { Write-Host "SKIP  $where (no syntax check)" -ForegroundColor DarkGray }
            continue
        }
        $r = Test-Syntax $cpp
        if ($r[0]) {
            if (-not $Quiet) { Write-Host "PASS  $where" -ForegroundColor Green }
        } else {
            $failed++
            Write-Host "FAIL  $where" -ForegroundColor Red
            ($r[1] -split "`n" | Select-Object -First 6) | ForEach-Object { Write-Host "      $_" }
        }
        continue
    }

    if ($ex.Kind -eq 'req') {
        $req = Join-Path $out "$tag.req"
        Set-Content -Path $req -Value ($ex.Body -join "`n") -Encoding UTF8
        $prev = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        $log  = (& $dilc $req -o $out 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
        $code = $LASTEXITCODE
        $ErrorActionPreference = $prev
        $ok   = ($code -eq 0) -and -not ($log -match ': warning: ')
        $note = $log
        if ($ok -and $clang) {
            $r = Test-Syntax (Join-Path $out "$tag.req.cpp")
            $ok = $r[0]
            if ($r[1]) { $note = if ($note) { "$note`n$($r[1])" } else { $r[1] } }
        }
        if ($Line -and $Line -ne $ex.Line) { $n--; continue }   # written only for a block that uses it
        $where = "$($ex.Doc):$($ex.Line)"
        if ($ok) {
            if (-not $Quiet) { Write-Host "PASS  $where" -ForegroundColor Green }
        } else {
            $failed++
            Write-Host "FAIL  $where" -ForegroundColor Red
            ($note -split "`n" | Select-Object -First 6) | ForEach-Object { Write-Host "      $_" }
        }
        continue
    }

    $file = Join-Path $out "$tag.dil"
    if (Test-WholeFile $ex.Body) {
        $text = $ex.Body -join "`n"
    } else {
        $text = "DocExample : Item {`n" + (($ex.Body | ForEach-Object { "    $_" }) -join "`n") + "`n}"
    }
    Set-Content -Path $file -Value $text -Encoding UTF8

    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    # An example that writes Accessible.* is an app that asked for it
    # (dil_app ACCESSIBILITY); without the word dilc warns that it is left out.
    $a11y = @()
    if ($text -match 'Accessible\.') { $a11y = @('--accessibility') }
    # ```dil requests: the last ```req block above it, written out already.
    if ($ex.Uses) {
        $a11y += @('--requests', (Join-Path $out (($ex.Doc -replace '[\\/.]', '_') + "_$($ex.Uses).req")))
    }
    $log  = (& $dilc $file -o $out --controls $controls --style material --module audio --module inbound --module tray --module dynamic @a11y 2>&1 |
             ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev

    # An example is meant to compile without a word from dilc.
    $ok   = ($code -eq 0) -and -not ($log -match ': warning: ')
    $note = $log
    if ($ok -and $clang) {
        $r = Test-Syntax (Join-Path $out "$tag.dil.cpp")
        $ok = $r[0]
        if ($r[1]) { $note = if ($note) { "$note`n$($r[1])" } else { $r[1] } }
    }

    $where = "$($ex.Doc):$($ex.Line)"
    if ($ok) {
        if (-not $Quiet) { Write-Host "PASS  $where" -ForegroundColor Green }
    } else {
        $failed++
        Write-Host "FAIL  $where" -ForegroundColor Red
        ($note -split "`n" | Select-Object -First 6) | ForEach-Object { Write-Host "      $_" }
    }
}

Write-Host ''
if ($failed) { Write-Host "$failed of $n example(s) failed" -ForegroundColor Red }
else         { Write-Host "all $n examples compiled" -ForegroundColor Green }
exit $failed
