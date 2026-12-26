<#
.SYNOPSIS
    The script suites' shared build: dot-source it, then hand Invoke-DilCl the
    same `cl ...` line the suite used to put in its build.bat.

.DESCRIPTION
    Every *-dtest.ps1 used to compile the whole runtime (dil\runtime, dil\render,
    dil\test, the generated controls) from scratch on every run, a hundred-odd
    files per suite and a hundred-odd suites. Invoke-DilCl splits that line:

    - The sources under dil\ (and the controls Get-DilControls generated) are
      shared. They compile into build\dt-objs\<key>\, where <key> hashes the
      flags that change what cl writes (defines, /O2, /W4, /utf-8, the compiler
      itself) and the include dirs a runtime file may use (the repo root,
      anything under dil\ or build\dt-objs) -- never the suite's own gen dir.
      A shared object is compiled again only when its source or one of the
      repo headers it included (cl /sourceDependencies) is newer than it, so
      two suites with the same flags share one set of objects, and a second
      run compiles nothing of the runtime at all.
    - The rest (the test's own .cpp, its .dil's generated code) compiles into
      <Work>\obj on every run, as before.
    - Then cl links the lot into the /Fe exe, with the line's /link options.

    A named mutex per key makes suites that run side by side (tests\dil-test.ps1)
    wait for each other instead of compiling the same object twice; the second
    one finds it built. vcvars64.bat's environment is read once and kept in
    build\dt-objs\vcenv-*.txt, so no suite pays its seconds again.

    The line is split on spaces, as cmd split it in the build.bat before: paths
    with spaces were never supported there either.

.EXAMPLE
    . (Join-Path $root 'tests\harness\dil-cl.ps1')
    $out = Invoke-DilCl $cl -Work $work
    if ($LASTEXITCODE -ne 0) { ... }
#>

$script:DilRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$script:DilObjs = Join-Path $script:DilRoot 'build\dt-objs'

function Get-DilHash([string] $text) {
    $sha = [System.Security.Cryptography.SHA1]::Create()
    $bytes = $sha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($text))
    return (($bytes | ForEach-Object { $_.ToString('x2') }) -join '').Substring(0, 12)
}

# Runs $body holding the named mutex $name (one per object dir or gen dir).
function Invoke-DilLocked([string] $name, [scriptblock] $body) {
    $m = New-Object System.Threading.Mutex($false, "Local\dil-$name")
    try {
        try { [void]$m.WaitOne() } catch [System.Threading.AbandonedMutexException] { }   # its holder died: ours now
        & $body
    } finally {
        $m.ReleaseMutex()
        $m.Dispose()
    }
}

# vcvars64's environment, in this process: read once per Visual Studio install.
function Use-DilVcEnv {
    if ($env:DIL_VCENV_DONE) { return }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs      = & $vswhere -latest -products * -property installationPath
    $vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    New-Item -ItemType Directory -Force -Path $script:DilObjs | Out-Null
    $file = Join-Path $script:DilObjs ("vcenv-{0}.txt" -f (Get-DilHash "$vcvars|$((Get-Item $vcvars).LastWriteTimeUtc.Ticks)"))
    if (-not (Test-Path $file)) {
        Invoke-DilLocked 'vcenv' {
            if (Test-Path $file) { return }
            $lines = & cmd /d /c "call `"$vcvars`" >nul 2>&1 && set"
            if ($LASTEXITCODE -ne 0 -or -not ($lines -match '^VCToolsInstallDir=')) { throw "vcvars64.bat failed: $vcvars" }
            $tmp = "$file.$PID"
            Set-Content -Path $tmp -Value $lines -Encoding UTF8
            Move-Item -Force $tmp $file
        }
    }
    foreach ($line in Get-Content $file) {
        $i = $line.IndexOf('=')
        if ($i -gt 0) { [Environment]::SetEnvironmentVariable($line.Substring(0, $i), $line.Substring($i + 1), 'Process') }
    }
    $env:DIL_VCENV_DONE = '1'
}

# A response file's text: one argument a line; an option and its value
# (/sourceDependencies <dir>) share one, unquoted.
function Format-DilRsp([string[]] $argv) {
    return (($argv | ForEach-Object { if ($_ -match '\s' -and $_ -notmatch '^/') { '"' + $_ + '"' } else { $_ } }) -join "`r`n")
}

# A cl line's two halves: what cl reads, and what follows /link, the linker's.
function Split-DilLink([string[]] $argv) {
    $at = -1
    for ($i = 0; $i -lt $argv.Count; $i++) { if ($argv[$i] -ieq '/link') { $at = $i; break } }
    if ($at -lt 0) { return [pscustomobject]@{ Cl = $argv; Link = @() } }
    $cl   = if ($at -gt 0) { @($argv[0..($at - 1)]) } else { @() }
    $link = if ($at + 1 -lt $argv.Count) { @($argv[($at + 1)..($argv.Count - 1)]) } else { @() }
    return [pscustomobject]@{ Cl = $cl; Link = $link }
}

# Whether the response files a link left say what `$argv` says now.
function Test-DilRspCurrent([string] $rsp, [string[]] $argv) {
    $p = Split-DilLink $argv
    if (-not (Test-Path $rsp) -or (Get-Content -Raw $rsp).Trim() -ne (Format-DilRsp $p.Cl).Trim()) { return $false }
    $had = if (Test-Path "$rsp.link") { "$(Get-Content -Raw "$rsp.link")".Trim() } else { '' }
    return $had -eq (Format-DilRsp $p.Link).Trim()
}

# cl with a response file: no 8191-character command line, and stderr as plain lines.
# What follows /link goes on the command line itself (a few options and
# libraries; cl hands the linker no response file of its own), and beside the
# response file as <rsp>.link, for Test-DilRspCurrent: cl takes no /link from
# inside its response file -- it answered "ignoring unknown option" for each
# option after it, so /INCREMENTAL:NO and the host dilc's /MANIFEST:EMBED (its
# UTF-8 code page) never reached the linker (review 2026-11-14d). A .lib there
# still linked: cl hands on any file it is given.
function Invoke-DilClRaw([string] $rsp, [string[]] $argv) {
    $p = Split-DilLink $argv
    Set-Content -Path $rsp -Encoding ASCII -Value (Format-DilRsp $p.Cl)
    $tail = @()
    if ($p.Link.Count) {
        Set-Content -Path "$rsp.link" -Encoding ASCII -Value (Format-DilRsp $p.Link)
        $tail = @('/link') + @($p.Link)
    } else {
        Remove-Item -Force -ErrorAction SilentlyContinue -LiteralPath "$rsp.link"
    }
    $eap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $out = @(& cl.exe "@$rsp" @tail 2>&1 | ForEach-Object { "$_" })
    $code = $LASTEXITCODE
    $ErrorActionPreference = $eap
    return [pscustomobject]@{ Out = $out; Code = $code }
}

# Is this include dir one a shared (dil\) source may be compiled with?
function Test-DilSharedInclude([string] $dir) {
    $d = [IO.Path]::GetFullPath($dir).TrimEnd('\')
    $r = $script:DilRoot.TrimEnd('\')
    return ($d -ieq $r) -or $d.StartsWith("$r\dil\", 'OrdinalIgnoreCase') -or $d.StartsWith("$($script:DilObjs)\", 'OrdinalIgnoreCase')
}

# A runtime source: under dil\ (or the controls Get-DilControls made), but not in
# a suite's own folder -- dil\test\proof holds a .ps1 and its .dil, and its .cpp
# includes the screen's header from the suite's gen dir.
$script:DilSuiteDirs = @{}
function Test-DilSharedSource([string] $src) {
    $s = [IO.Path]::GetFullPath($src)
    if ($s.StartsWith("$($script:DilObjs)\", 'OrdinalIgnoreCase')) { return $true }
    if (-not $s.StartsWith("$($script:DilRoot)\dil\", 'OrdinalIgnoreCase')) { return $false }
    $d = Split-Path -Parent $s
    if (-not $script:DilSuiteDirs.ContainsKey($d)) {
        $script:DilSuiteDirs[$d] = [bool](Get-ChildItem $d -File | Where-Object { $_.Extension -in '.ps1', '.dil' } | Select-Object -First 1)
    }
    return -not $script:DilSuiteDirs[$d]
}

# What a finished build left: the file's length and time, written beside it as
# <file>.ok once cl (or the link) has said it succeeded. A run killed half way
# -- the session reaped for memory, 2026-10-31 -- left truncated objects newer
# than their sources, which then looked current and failed every link after
# ("LNK1136: invalid or corrupt file") until build\dt-objs was cleared by hand.
function Get-DilOkLine([string] $file) {
    $i = Get-Item -LiteralPath $file
    return "$($i.Length)|$($i.LastWriteTimeUtc.Ticks)"
}
function Set-DilOk([string] $file) {
    if (Test-Path -LiteralPath $file) { Set-Content -LiteralPath "$file.ok" -Encoding ASCII -Value (Get-DilOkLine $file) }
}
function Test-DilOk([string] $file) {
    $ok = "$file.ok"
    if (-not (Test-Path -LiteralPath $file) -or -not (Test-Path -LiteralPath $ok)) { return $false }
    return ((Get-Content -LiteralPath $ok -TotalCount 1) -eq (Get-DilOkLine $file))
}

# Is $obj older than its source or any repo header the last compile read -- or
# not one a finished compile left (Test-DilOk)?
function Test-DilStale([string] $src, [string] $obj, [string] $dep, [hashtable] $times) {
    if (-not (Test-Path $obj) -or -not (Test-Path $dep)) { return $true }
    if (-not (Test-DilOk $obj)) { return $true }
    $t = (Get-Item $obj).LastWriteTimeUtc
    if ((Get-Item $src).LastWriteTimeUtc -gt $t) { return $true }
    try { $json = Get-Content -Raw $dep | ConvertFrom-Json } catch { return $true }
    $r = $script:DilRoot
    foreach ($h in $json.Data.Includes) {
        # Only the repo's own headers move; the SDK's and the compiler's are in the key.
        if (-not $h.StartsWith($r, 'OrdinalIgnoreCase')) { continue }
        if (-not $times.ContainsKey($h)) {
            $times[$h] = if (Test-Path -LiteralPath $h) { (Get-Item -LiteralPath $h).LastWriteTimeUtc } else { [DateTime]::MaxValue }
        }
        if ($times[$h] -gt $t) { return $true }
    }
    return $false
}

<#
    Compiles the stale ones of $Srcs into $Dir (one subdir per source dir, as
    /Fo and /sourceDependencies name files by basename), holding the mutex
    $Lock; adds every object to $All and cl's output to $Log. Returns
    @{ Failed = <cl's exit code, 0 if none>; Built = <sources compiled> }.
#>
function Build-DilObjs($Srcs, [string] $Dir, $Incs, $Flags, [string] $Lock, $All, $Log) {
    # A hashtable: the locked block runs in a scope of its own.
    $state = @{ Failed = 0; Built = 0 }
    Invoke-DilLocked $Lock {
        New-Item -ItemType Directory -Force -Path $Dir | Out-Null
        Set-Content -Path (Join-Path $Dir 'key.txt') -Encoding UTF8 -Value @(($Flags -join ' '), ($Incs -join ';'))
        $times = @{}
        foreach ($group in ($Srcs | Group-Object { Split-Path -Parent $_ })) {
            $rel  = if ($group.Name.StartsWith($script:DilRoot, 'OrdinalIgnoreCase')) { $group.Name.Substring($script:DilRoot.Length).TrimStart('\') } else { Get-DilHash $group.Name }
            $gdir = Join-Path $Dir ($rel -replace '[\/:]', '_')
            New-Item -ItemType Directory -Force -Path $gdir | Out-Null
            $stale = @()
            foreach ($s in $group.Group) {
                $obj = Join-Path $gdir ([IO.Path]::GetFileNameWithoutExtension($s) + '.obj')
                $All.Add($obj)
                if (Test-DilStale $s $obj (Join-Path $gdir ([IO.Path]::GetFileName($s) + '.json')) $times) { $stale += $s }
            }
            if (-not $stale.Count) { continue }
            # A source dir of generated code includes its own headers.
            $dirIncs = @($Incs) + @(if ($group.Name.StartsWith($script:DilObjs, 'OrdinalIgnoreCase')) { $group.Name })
            foreach ($s in $stale) { Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $gdir ([IO.Path]::GetFileName($s) + '.json')) }
            $argv = @('/nologo', '/c', '/MP') + $Flags + @($dirIncs | ForEach-Object { "/I$_" }) +
                    @("/Fo$gdir\", "/sourceDependencies $gdir\") + $stale
            # Not current until this compile says so: a stamp from before goes first.
            foreach ($s in $stale) { Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $gdir ([IO.Path]::GetFileNameWithoutExtension($s) + '.obj.ok')) }
            $r = Invoke-DilClRaw (Join-Path $gdir 'cl.rsp') $argv
            $r.Out | ForEach-Object { $Log.Add($_) }
            $state.Built += $stale.Count
            if ($r.Code -eq 0) {
                foreach ($s in $stale) { Set-DilOk (Join-Path $gdir ([IO.Path]::GetFileNameWithoutExtension($s) + '.obj')) }
            }
            if ($r.Code -ne 0) {
                # A half-written object must not look fresh next time.
                foreach ($s in $stale) {
                    Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $gdir ([IO.Path]::GetFileNameWithoutExtension($s) + '.obj'))
                }
                $state.Failed = $r.Code
                break
            }
        }
    }
    return $state
}

<#
    Builds what $Cl (a `cl ... /Fe<exe> /Fo<dir>\ /link ...` line) builds, with
    the shared sources out of build\dt-objs. Returns cl's output lines and sets
    $LASTEXITCODE, as `& cmd /c $bat 2>&1` did.
#>
function Invoke-DilCl([Parameter(Mandatory)] [string] $Cl, [Parameter(Mandatory)] [string] $Work) {
    Use-DilVcEnv
    $tokens = @($Cl -split '\s+' | Where-Object { $_ } | ForEach-Object { $_.Trim('"') })
    if ($tokens[0] -ieq 'cl' -or $tokens[0] -ieq 'cl.exe') { $tokens = @($tokens | Select-Object -Skip 1) }

    $flags = @(); $incs = @(); $srcs = @(); $inputs = @(); $linkOpts = @(); $exe = $null
    $inLink = $false
    foreach ($t in $tokens) {
        if ($inLink) { $linkOpts += $t; continue }
        if ($t -ieq '/link') { $inLink = $true; continue }
        if ($t -match '^[/-]Fe(.+)$') { $exe = $Matches[1]; continue }
        if ($t -match '^[/-](Fo|Fd)') { continue }
        if ($t -match '^[/-](MP\d*|nologo)$') { continue }
        if ($t -match '^[/-]I(.+)$') { $incs += $Matches[1]; continue }
        if ($t -match '^[/-]') { $flags += ($t -replace '^-', '/' -replace '^/Zi$', '/Z7'); continue }
        if ($t -match '\.(cpp|cc|cxx|c)$') { $srcs += [IO.Path]::GetFullPath($t); continue }
        $inputs += $t   # .obj / .lib / .res handed straight to the link
    }
    if (-not $exe) { throw "Invoke-DilCl: no /Fe in: $Cl" }
    if ($flags -contains '/c') { throw 'Invoke-DilCl: a /c line has no link to share objects for; run it as it is' }

    $shared = @($srcs | Where-Object { Test-DilSharedSource $_ })
    $own    = @($srcs | Where-Object { -not (Test-DilSharedSource $_) })
    return Invoke-DilBuild -Exe $exe -Work $Work -Flags $flags -Includes $incs -Shared $shared `
        -Own @(@{ Srcs = $own; Incs = $incs }) -Inputs $inputs -LinkOptions $linkOpts
}

<#
    What Invoke-DilCl does once it has split the line, for a caller that has
    the parts: the $Shared sources (under dil\ or build\dt-objs) compile with
    the $Includes a runtime file may use (the repo root, under dil\ or
    build\dt-objs); each of the $Own sets ( @{ Srcs; Incs } ) with its own
    include dirs (a bundle's probes each see only their own gen dir), into
    <Work>\obj-<key>. All of them only when stale: dilc rewrites a generated
    file only when its text changed, so an unchanged suite compiles nothing.
    Then the link, unless nothing was compiled and the exe is newer than all
    it is made of. Returns cl's output lines and sets $LASTEXITCODE.
#>
function Invoke-DilBuild([string] $Exe, [string] $Work, [string[]] $Flags, [string[]] $Includes, [string[]] $Shared,
                         [object[]] $Own = @(), [string[]] $Inputs = @(), [string[]] $LinkOptions = @()) {
    Use-DilVcEnv
    $Flags = @($Flags | ForEach-Object { $_ -replace '^-', '/' -replace '^/Zi$', '/Z7' })
    $sharedIncs = @($Includes | Where-Object { Test-DilSharedInclude $_ } | ForEach-Object { [IO.Path]::GetFullPath($_).TrimEnd('\') } | Select-Object -Unique)
    $clPath = (Get-Command cl.exe).Source
    $key = Get-DilHash (($Flags -join ' ') + '|' + ($sharedIncs -join ';') + '|' + $clPath)

    $all = New-Object System.Collections.Generic.List[string]
    $log = New-Object System.Collections.Generic.List[string]
    $sets = @(@{ Srcs = @($Shared); Dir = (Join-Path $script:DilObjs $key); Incs = $sharedIncs; Lock = $key })
    foreach ($o in $Own) {
        $incs = @($o.Incs | ForEach-Object { [IO.Path]::GetFullPath($_).TrimEnd('\') })
        $k = Get-DilHash (($Flags -join ' ') + '|' + ($incs -join ';') + '|' + $clPath)
        $sets += @{ Srcs = @($o.Srcs | ForEach-Object { [IO.Path]::GetFullPath($_) }); Dir = (Join-Path $Work "obj-$k"); Incs = $incs; Lock = "own-$k" }
    }
    $built = 0
    foreach ($set in $sets) {
        if (-not $set.Srcs.Count) { continue }
        $r = Build-DilObjs $set.Srcs $set.Dir $set.Incs $Flags $set.Lock $all $log
        if ($r.Failed) { $global:LASTEXITCODE = $r.Failed; return $log.ToArray() }
        $built += $r.Built
    }

    $argv = @('/nologo') + $Flags + @("/Fe$Exe") + @($all) + @($Inputs) + @('/link') + @($LinkOptions)
    $rsp  = Join-Path $Work 'cl-link.rsp'
    if (-not $built -and (Test-Path $Exe) -and (Test-DilOk $Exe) -and (Test-DilRspCurrent $rsp $argv)) {
        $t = (Get-Item $Exe).LastWriteTimeUtc
        $newer = @(@($all) + @($Inputs | Where-Object { Test-Path $_ }) | Where-Object { (Get-Item $_).LastWriteTimeUtc -gt $t })
        if (-not $newer.Count) { $global:LASTEXITCODE = 0; return $log.ToArray() }
    }
    # No exe left from before: a link that fails must not leave one that looks current.
    if (Test-Path -LiteralPath $Exe) { Remove-Item -Force -LiteralPath $Exe }
    Remove-Item -Force -ErrorAction SilentlyContinue -LiteralPath "$Exe.ok"
    $r = Invoke-DilClRaw $rsp $argv
    $r.Out | ForEach-Object { $log.Add($_) }
    if ($r.Code -eq 0) { Set-DilOk $Exe }
    $global:LASTEXITCODE = $r.Code
    return $log.ToArray()
}

<#
    The C++ of every control for one style, generated once into a dir under
    build\dt-objs that every suite with the same style and dilc arguments uses
    (and whose objects Invoke-DilCl then shares too). Generated again only when
    dilc or a control's .dil changed. Returns the dir; its *.dil.cpp are the
    sources to add, and the dir goes on the line as /I<dir>.
#>
function Get-DilControls([Parameter(Mandatory)] [string] $Dilc, [string] $Style = 'material', [string[]] $Extra = @()) {
    $ctl   = Join-Path $script:DilRoot 'dil\controls'
    $files = @{}
    # common\, then the styles this one stands on (controls\<style>\base.txt, the
    # furthest first), then the style itself: a file nearer the style wins, as
    # dilc's loader has it (style_dirs()).
    $chain = @($Style)
    for ($i = 0; $i -lt $chain.Count -and $chain.Count -lt 8; $i++) {
        $baseFile = Join-Path (Join-Path $ctl $chain[$i]) 'base.txt'
        if (-not (Test-Path $baseFile)) { break }
        $base = @(Get-Content $baseFile | Where-Object { $_.Trim() })[0]
        if (-not $base -or $chain -contains $base.Trim()) { break }
        $chain += $base.Trim()
    }
    foreach ($f in Get-ChildItem (Join-Path $ctl 'common') -Filter *.dil) { $files[$f.Name] = $f }
    for ($i = $chain.Count - 1; $i -ge 0; $i--) {
        foreach ($f in Get-ChildItem (Join-Path $ctl $chain[$i]) -Filter *.dil) { $files[$f.Name] = $f }
    }
    $d = Get-Item $Dilc
    # One dir per dilc as well: build\dilc and build\dilc-host would otherwise take turns regenerating it.
    $out = Join-Path $script:DilObjs ("controls-$Style-" + (Get-DilHash ("$Style|" + ($Extra -join ' ') + "|$($d.FullName)")))
    # Every .dil under dil\controls (art, Theme and imports included), not only the
    # ones compiled: a control's output depends on what it imports.
    $stamp = @("$($d.FullName)|$($d.Length)|$($d.LastWriteTimeUtc.Ticks)") +
             @(Get-ChildItem $ctl -Recurse -File | Sort-Object FullName | ForEach-Object { "$($_.FullName)|$($_.LastWriteTimeUtc.Ticks)" })
    $stamp = Get-DilHash ($stamp -join "`n")
    $stampFile = Join-Path $out '.stamp'
    if ((Test-Path $stampFile) -and (Get-Content $stampFile) -eq $stamp) { return $out }
    Invoke-DilLocked ('ctl-' + (Split-Path -Leaf $out)) {
        if ((Test-Path $stampFile) -and (Get-Content $stampFile) -eq $stamp) { return }
        if (Test-Path $out) { Remove-Item -Recurse -Force $out }
        New-Item -ItemType Directory -Force -Path $out | Out-Null
        foreach ($name in ($files.Keys | Sort-Object)) {
            $eap = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
            $log = & $Dilc $files[$name].FullName -o $out --controls $ctl --style $Style @Extra 2>&1 | ForEach-Object { "$_" }
            $code = $LASTEXITCODE; $ErrorActionPreference = $eap
            if ($code -ne 0) {
                $log | ForEach-Object { Write-Host $_ }
                throw "dilc failed on $name ($Style)"
            }
        }
        # Written last: a run that died half way leaves no stamp, so the next one starts over.
        Set-Content -Path $stampFile -Value $stamp -Encoding ASCII
    }
    return $out
}

# A copy of the controls an older run generated into a suite's own gen dir
# would shadow Get-DilControls' on /I<gen>: gone. The suite's own files stay,
# so their objects stay current.
function Clear-DilControlsCopy([Parameter(Mandatory)] [string] $Gen, [Parameter(Mandatory)] [string] $Controls) {
    foreach ($f in Get-ChildItem $Controls) {
        $p = Join-Path $Gen $f.Name
        if (Test-Path $p) { Remove-Item -Recurse -Force $p }
    }
}

<#
    Runs a dil::test exe with $TestArgs, its output streamed as it comes. A
    crash ends the process, and with many suites in one exe (a bundle) the
    tests after it would never run: so when the output says "Received a fatal
    error", the exe runs again with every test already reported (and the one
    that crashed) excluded, until a run ends without one. One crashed data row
    takes the rest of its test's rows with it. The last line is the totals of
    every run together, the line tests\dil-test.ps1 reads; $LASTEXITCODE is
    then what a single run's would have been (the failures, at most 127).
#>
function Invoke-DilTestExe([Parameter(Mandatory)] [string] $Exe, [string[]] $TestArgs = @()) {
    $done = New-Object System.Collections.Generic.HashSet[string]
    $p = 0; $f = 0; $s = 0; $runs = 0; $crashes = 0
    while ($true) {
        $argv = @($TestArgs) + @($done | ForEach-Object { "-$_" })
        $crashed = $null; $totals = $false
        $eap = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        & $Exe @argv 2>&1 | ForEach-Object {
            $line = "$_"
            if ($line -match '^(PASS|FAIL!|SKIP|XFAIL|XPASS) *: (\w+)::(\w+)\(') { [void]$done.Add("$($Matches[2])/$($Matches[3])") }
            if ($line -match '^FAIL!  : (\w+)::(\w+)\(.*Received a fatal error') { $crashed = "$($Matches[1])/$($Matches[2])" }
            if ($line -match '^Totals: (\d+) passed, (\d+) failed, (\d+) skipped') {
                $p += [int]$Matches[1]; $f += [int]$Matches[2]; $s += [int]$Matches[3]; $totals = $true
                if ($runs -or $crashed) { $line = $line -replace '^Totals:', 'Totals (this run):' }
            }
            $line
        }
        $code = $LASTEXITCODE
        $ErrorActionPreference = $eap
        $runs++
        if (-not $crashed -and $totals) { break }
        if (-not $crashed) {
            # Died with no word from the crash handler (killed, stack overflow): nothing to resume from.
            "FAIL!  : $(Split-Path -Leaf $Exe) exited $code without its totals"
            $f++
            break
        }
        $crashes++
        "--- $crashed crashed; running the tests after it ($crashes) ---"
        if ($crashes -ge 20) { '--- 20 crashes: giving up ---'; break }
    }
    if ($runs -gt 1) { "Totals: $p passed, $f failed, $s skipped (over $runs runs, $crashes crashed)" }
    $global:LASTEXITCODE = [Math]::Min($f, 127)
}

<#
    A bundle: several dil::test suites of one folder, which used to be built
    each into an exe of its own with the same flags and runtime, built into one
    and run in one process. $Suites are 'suite.cpp' or 'screen.dil|suite.cpp'
    (or 'a.dil,b.dil|suite.cpp') strings, relative to $Dir; a screen's .dil compiles into a gen dir of its
    own, and its suite's .cpp sees only that one (with the controls of $Style
    when -Controls). $Shared is the runtime the scripts linked. The suites'
    DIL_TEST names and their files' non-static symbols must differ. Builds
    into build\<Name>, then runs the exe through Invoke-DilTestExe with
    $TestArgs; $LASTEXITCODE is its result. Throws when it does not build.

    A bundle's script is named *-bundle.ps1, not *-dtest.ps1: tests\dil-test.sh
    runs every *-dtest.ps1 through its bash port, and there the suites keep
    running one by one (a bundle has no port: it would be a skip).
#>
function Invoke-DilBundle([Parameter(Mandatory)] [string] $Name, [Parameter(Mandatory)] [string] $Dir,
                          [Parameter(Mandatory)] [string[]] $Suites, [Parameter(Mandatory)] [string[]] $Shared,
                          [Parameter(Mandatory)] [string[]] $Flags, [string[]] $Libs = @(),
                          [switch] $Controls, [string] $Style = 'material', [string[]] $TestArgs = @(), [switch] $Quiet) {
    $root = $script:DilRoot
    $work = Join-Path $root "build\$Name"
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    $dilc = if ($env:DILC) { $env:DILC } else { Join-Path $root 'build\dilc\bin\dilc.exe' }
    if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }

    $incs = @($root)
    $ctlCpp = @()
    $dilArgs = @()
    if ($Controls) {
        $ctlGen = Get-DilControls -Dilc $dilc -Style $Style
        $incs += $ctlGen
        $ctlCpp = @(Get-ChildItem $ctlGen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName })
        $dilArgs = @('--controls', (Join-Path $root 'dil\controls'), '--style', $Style)
    }
    # No two screens with one type name of two layouts (Test-DilBundleNames).
    Test-DilBundleNames @($Suites | Where-Object { $_ -match '\|' } | ForEach-Object {
        $p = @($_ -split '\|')
        @{ Suite = $p[1]; Dils = @($p[0] -split ',' | ForEach-Object { Join-Path $Dir $_ }) }
    })

    $own = @()
    foreach ($s in $Suites) {
        # 'screen.dil|suite.cpp', or 'suite.cpp' alone, and after a second |
        # what dilc is given for that screen alone: 'x.dil|x.cpp|--accessibility'.
        $parts = @($s -split '\|')
        $cpp = Join-Path $Dir $(if ($parts.Count -gt 1) { $parts[1] } else { $parts[0] })
        $ownArgs = @(if ($parts.Count -gt 2) { $parts[2] -split ' ' | Where-Object { $_ } })
        $set = @{ Srcs = @($cpp); Incs = $incs }
        if ($parts.Count -gt 1) {
            # 'a.dil,b.dil|suite.cpp': a screen made of several files, into one gen dir.
            $dils = @($parts[0] -split ',')
            $gen  = Join-Path $work ('gen-' + [IO.Path]::GetFileNameWithoutExtension($dils[0]))
            New-Item -ItemType Directory -Force -Path $gen | Out-Null
            foreach ($d in $dils) {
                & $dilc (Join-Path $Dir $d) -o $gen @dilArgs @ownArgs
                if ($LASTEXITCODE -ne 0) { throw "dilc failed on $d" }
            }
            $set = @{ Srcs = @($cpp) + @(Get-ChildItem $gen -Filter '*.cpp' | ForEach-Object { $_.FullName }); Incs = @($incs) + $gen }
        }
        $own += $set
    }

    $exe = Join-Path $work "$Name.exe"
    $out = Invoke-DilBuild -Exe $exe -Work $work -Flags $Flags -Includes $incs -Shared ($ctlCpp + $Shared) -Own $own `
        -LinkOptions (@('/INCREMENTAL:NO') + $Libs)
    if ($LASTEXITCODE -ne 0) {
        $errs = @($out | Where-Object { "$_" -match 'error' })
        # (nothing that says "error": the end of what the build did say, or there is nothing to go by)
        if (-not $errs.Count) { $errs = @("cl ended with $LASTEXITCODE and no error line; the end of what it said:") + @($out | Select-Object -Last 15) }
        # (to the host: a caller that keeps this function's output loses it with the throw)
        $errs | ForEach-Object { Write-Host "$_" }
        throw 'the test did not build'
    }
    $ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
    if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
    if (-not $Quiet) { "built $exe" }
    # In build\<Name>: a suite that writes a file where it runs (platform's
    # settings) writes it there, as its own script ran it in its work dir.
    Push-Location $work
    try { Invoke-DilTestExe $exe $TestArgs } finally { Pop-Location }
}

<#
    The bundle's screens, as @{ Suite; Dils } entries: throws when two of them
    define a struct, enum or component of one name differently. dilc writes
    each into namespace ui with its members inline, so the linker keeps one of
    the two layouts for both without a word, and the suite it does not fit
    crashes or corrupts its heap (stage5-test.dil's Person and table-test.dil's,
    2026-10-30). The same text in both is the same class, and is let be. The
    top-level blocks are found by their braces, strings set aside.
#>
function Test-DilBundleNames([object[]] $Screens) {
    $seen = @{}
    $clash = @()
    foreach ($sc in $Screens) {
        foreach ($f in $sc.Dils) {
            $lines = Get-Content $f
            $depth = 0; $name = $null; $text = ''
            foreach ($line in $lines) {
                $code = ($line -replace '"([^"\\]|\\.)*"', '""') -replace '//.*$', ''
                if ($depth -eq 0 -and -not $name -and $code -match '^(?:struct|enum)\s+(\w+)|^([A-Z]\w*)\s*:\s*[A-Z]\w*') {
                    $name = if ($Matches[1]) { $Matches[1] } else { $Matches[2] }
                    $text = ''
                }
                if ($name) { $text += ($code.Trim() + ' ') }
                $depth += ([regex]::Matches($code, '\{')).Count - ([regex]::Matches($code, '\}')).Count
                if ($name -and $depth -le 0 -and $code -match '\}') {
                    $t = $text -replace '\s+', ' '
                    if ($seen.ContainsKey($name) -and $seen[$name].Text -ne $t) {
                        $clash += "ui::$name is defined by $($seen[$name].Where) and, differently, by $f ($($sc.Suite))"
                    } elseif (-not $seen.ContainsKey($name)) {
                        $seen[$name] = @{ Text = $t; Where = "$f ($($sc.Suite))" }
                    }
                    $name = $null; $depth = 0
                }
            }
        }
    }
    if ($clash.Count) {
        throw ("two screens of the bundle name a type alike; one exe holds one layout for both:`n  " + ($clash -join "`n  ") +
               "`nrename one (pathview-test.dil's PathCard, stage5-test.dil's SortPerson)")
    }
}
