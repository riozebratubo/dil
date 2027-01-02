<#
.SYNOPSIS
    Installs a DIL version: dil/ from the git tag of that name, with its dilc built, under C:\DIL\<version>.

.DESCRIPTION
    A thin wrapper around dil-install.cmake, which does the work (and which an app's configure runs on
    its own, through dil-use.cmake, when its Manifest.json's "dil" names a version not installed yet --
    so this is only needed to install ahead of time, reinstall, or look).

    The tag is the bare version ("1.0.0", never "v1.0.0") in this repository; only its dil/ is taken.
    The folder is $env:DIL_HOME\<version> when DIL_HOME is set, else C:\DIL\<version>:

        dil\              dil/ at the tag
        build.ps1, ...    the tag's build scripts and the tools they call: the install builds apps
                          on its own (build.ps1 -LocalDil), which is what Build All runs
        build\dilc\       dilc's build, bin\dilc.exe
        build\host\       dil/ configured on its own (what built dilc)
        support\<key>\    dil_support, built once per set of app flags as apps ask for it
        installed.txt     written last; a folder without it is installed again from scratch

.EXAMPLE
    .\dil-install.ps1 1.0.0
    .\dil-install.ps1 1.0.0 -Force
    .\dil-install.ps1 1.*          # a selector: the newest 1.x.x.x (DIL_VERSIONS.md)
    .\dil-install.ps1 1.0.0.8 -Local # this checkout's files as they are now, as 1.0.0.8 (no tag needed)
    .\dil-install.ps1 1.0.0 -GitHub  # the tag on GitHub, whatever this clone has fetched
    .\dil-install.ps1 -List
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0)] [string] $Version,
    [switch] $Force,
    [switch] $List,
    # The working tree, uncommitted changes included, installed as $Version.
    [switch] $Local,
    # The version's tag in DIL's GitHub repository ($env:DIL_GITHUB_REPO names another).
    [switch] $GitHub,
    # Where versions go; the default is $env:DIL_HOME, else C:\DIL.
    [string] $DilHome
)
$ErrorActionPreference = 'Stop'

# Visual Studio's CMake: new enough to know its own generator, which dilc's build uses.
$cmake = $null
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path $vswhere) {
    $vs = & $vswhere -latest -products * -property installationPath
    if ($vs) {
        $c = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
        if (Test-Path $c) { $cmake = $c }
    }
}
if (-not $cmake) {
    $c = Get-Command cmake -ErrorAction SilentlyContinue
    if ($c) { $cmake = $c.Source } else { throw 'no CMake found (Visual Studio''s, or one on PATH)' }
}

$script = Join-Path $PSScriptRoot 'dil-install.cmake'
$defs = @()
if ($DilHome) { $defs += "-DDIL_HOME=$($DilHome -replace '\\', '/')" }
if ($List) {
    & $cmake -DLIST=ON @defs -P $script
} else {
    if (-not $Version) { throw 'usage: .\dil-install.ps1 <version> [-Local | -GitHub] [-Force] [-DilHome <dir>]   or   .\dil-install.ps1 -List' }
    if ($Force) { $defs += '-DFORCE=ON' }
    if ($Local) { $defs += '-DLOCAL=ON' }
    if ($GitHub) { $defs += '-DGITHUB=ON' }
    & $cmake "-DVERSION=$Version" @defs -P $script
}
exit $LASTEXITCODE
