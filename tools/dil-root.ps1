# Which DIL checkout builds an app, for the build scripts (BUILD.md, "Which DIL builds an app").
# Dot-source it. The first of:
#   1. -DilRoot <dir> on the command line;
#   2. DIL_ROOT in the environment -- unless a DIL build script set it for its own children
#      (DIL_ROOT_SET_BY_SCRIPT holds that value: a script run in this session leaves both behind);
#   3. dil-root.txt, the nearest at or above the app's folder: its first line that is neither empty
#      nor a # comment names the folder, relative to the file's own folder, or full;
#   4. the checkout whose script runs.
# find-dil.cmake follows the same order for an app configured without these scripts (an IDE), with
# a checkout at or above the app, or a dil/ beside it, in place of 4.

# A DIL checkout: dil-use.cmake and dil\CMakeLists.txt.
function Test-DilCheckout([string] $Dir) {
    return [bool]($Dir -and (Test-Path -LiteralPath (Join-Path $Dir 'dil-use.cmake') -PathType Leaf) -and
                  (Test-Path -LiteralPath (Join-Path $Dir 'dil\CMakeLists.txt') -PathType Leaf))
}

# The full path of $Path, relative ones from the current location (not the process's folder).
function Get-DilFullPath([string] $Path) {
    return $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path).TrimEnd('\', '/')
}

# The nearest dil-root.txt at or above $Dir: @{ Path; From }, or $null.
function Read-DilRootFile([string] $Dir) {
    $d = $Dir
    while ($d) {
        $f = Join-Path $d 'dil-root.txt'
        if (Test-Path -LiteralPath $f -PathType Leaf) {
            $line = Get-Content -LiteralPath $f | ForEach-Object { $_.Trim() } |
                Where-Object { $_ -and -not $_.StartsWith('#') } | Select-Object -First 1
            if (-not $line) { throw "$f names no folder" }
            $p = if ([IO.Path]::IsPathRooted($line)) { $line } else { Join-Path $d $line }
            return @{ Path = [IO.Path]::GetFullPath($p).TrimEnd('\', '/'); From = $f }
        }
        $up = Split-Path -Parent $d
        if (-not $up -or $up -eq $d) { break }
        $d = $up
    }
    return $null
}

# The checkout that builds the app in $App (a folder, or '' when there is none), with $Here the
# checkout whose script runs.
function Resolve-DilRoot([string] $Explicit, [string] $App, [string] $Here) {
    $pick = $null
    if ($Explicit) {
        $pick = @{ Path = Get-DilFullPath $Explicit; From = '-DilRoot' }
    } elseif ($env:DIL_ROOT -and $env:DIL_ROOT -ne $env:DIL_ROOT_SET_BY_SCRIPT) {
        $pick = @{ Path = Get-DilFullPath $env:DIL_ROOT; From = 'DIL_ROOT' }
    } elseif ($App -and (Test-Path -LiteralPath $App -PathType Container)) {
        $pick = Read-DilRootFile (Get-DilFullPath $App)
    }
    if (-not $pick) { return (Get-DilFullPath $Here) }
    if (-not (Test-DilCheckout $pick.Path)) {
        throw "$($pick.From) names $($pick.Path), which is not a DIL checkout (no dil-use.cmake and dil\CMakeLists.txt in it)"
    }
    return $pick.Path
}

# Hands the build to another checkout's own $Script (build.ps1, tools\preview.ps1) with the same
# arguments, so its scripts and its dil\ go together; returns that script's exit code. DIL_ROOT is
# that checkout for the call, and what it was before afterwards.
function Invoke-DilAt([string] $Root, [string] $Script, [hashtable] $Bound) {
    $b = @{} + $Bound
    $b.Remove('DilRoot') | Out-Null
    $saved = $env:DIL_ROOT, $env:DIL_ROOT_SET_BY_SCRIPT
    Write-Host "DIL         $Root (its $Script builds this)"
    try {
        $env:DIL_ROOT = $Root
        $env:DIL_ROOT_SET_BY_SCRIPT = $null
        $global:LASTEXITCODE = 0
        & (Join-Path $Root $Script) @b | Out-Host
        return [int]$LASTEXITCODE
    } finally {
        $env:DIL_ROOT, $env:DIL_ROOT_SET_BY_SCRIPT = $saved
    }
}

# True when the build folder $Build was configured for an app in another folder than $App: the app
# has moved (a build folder is named after the app, not after where it is), or another app of the
# same name was built. CMake refuses such a folder ("does not match the source").
function Test-DilBuildMoved([string] $Build, [string] $App) {
    $cache = Join-Path $Build 'CMakeCache.txt'
    if (-not (Test-Path -LiteralPath $cache -PathType Leaf)) { return $false }
    $m = Select-String -LiteralPath $cache -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.+)$' -Encoding UTF8 | Select-Object -First 1
    if (-not $m) { return $false }
    return ($m.Matches[0].Groups[1].Value.Replace('/', '\').TrimEnd('\') -ne (Get-DilFullPath $App).Replace('/', '\'))
}

# Deletes the build folder $Build when it is another folder's (Test-DilBuildMoved), so the
# configure that follows starts it again.
function Clear-MovedDilBuild([string] $Build, [string] $App) {
    if (-not (Test-DilBuildMoved $Build $App)) { return }
    Write-Host "build\$(Split-Path $Build -Leaf) was made for this app in another folder; starting it again"
    Remove-Item -LiteralPath $Build -Recurse -Force
}
