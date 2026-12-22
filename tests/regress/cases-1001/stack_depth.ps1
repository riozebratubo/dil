# Probe: how deep each construct may nest, and how long each chain may be,
# before dilc gives up -- and whether it then says so (exit 1 with an error)
# or dies (exit 0xC00000FD, no message: the stack overflow of the 2026-10-01
# review).
#
# With -Clang, what dilc accepts is also put through the NDK clang
# (-fsyntax-only), and with -Msvc through cl /Zs: a C++ compiler has limits of
# its own -- clang 256 levels of brackets; MSVC 128 nested blocks (C1061) and a
# `?:` chain somewhere past 400 (C1026) -- and what dilc lets through has to be
# inside them.
#
# Writes its inputs under build/dil-review-1001/gen and prints, per construct,
# what happened at each size: ok, err (refused in words), STACK, or CXX(which)
# (dilc took it, that C++ compiler did not).
#
#   pwsh tests/regress/cases-1001/stack_depth.ps1 [-Dilc dilc.exe] [-Clang] [-Msvc]
param(
    [string]$Dilc = "$PSScriptRoot\..\..\..\build\dilc\bin\dilc.exe",
    [switch]$Clang,
    [switch]$Msvc
)

$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
$gen = Join-Path $root "build\dil-review-1001\gen"
$out = Join-Path $root "build\dil-review-1001\depth"
New-Item -ItemType Directory -Force $gen | Out-Null
New-Item -ItemType Directory -Force $out | Out-Null

$cxx = $null
if ($Clang) {
    $sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
    $ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
    $cxx = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'
}

$vcvars = $null
if ($Msvc) {
    $vcvars = Get-ChildItem "C:\Program Files\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat" -ErrorAction SilentlyContinue |
              Select-Object -Last 1 -ExpandProperty FullName
    if (-not $vcvars) { Write-Host "no vcvars64.bat found: -Msvc is ignored" }
}

function Rep([string]$s, [int]$n) { return ($s * $n) }

# name = @(kind, maker). kind 'nest': one thing inside another; 'chain': one after another.
$makers = [ordered]@{
    "sum"      = @('chain', { param($n) "G : Item {`n    property int s: " + ((1..$n | ForEach-Object { "1" }) -join " + ") + "`n}`n" })
    "concat"   = @('chain', { param($n) "G : Item {`n    property string a: `"x`"`n    property string s: " + ((1..$n | ForEach-Object { "a" }) -join " + ") + "`n}`n" })
    "ternary"  = @('chain', { param($n) "G : Item {`n    property int k: 0`n    property int s: " + ((1..$n | ForEach-Object { "k == $_ ? $_ : " }) -join "") + "0`n}`n" })
    "elseif"   = @('chain', { param($n) "G : Item {`n    function f(k: int) -> int {`n        if (k == 0) { return 0 }`n" + ((1..$n | ForEach-Object { "        else if (k == $_) { return $_ }`n" }) -join "") + "        return -1`n    }`n    Text { text: `"{f(1)}`" }`n}`n" })
    "switch"   = @('chain', { param($n) "G : Item {`n    function f(k: int) -> int {`n        switch (k) {`n" + ((1..$n | ForEach-Object { "            case ${_}: return $_`n" }) -join "") + "            default: return -1`n        }`n    }`n    Text { text: `"{f(1)}`" }`n}`n" })
    "stmts"    = @('chain', { param($n) "G : Item {`n    property int k: 0`n    function f() {`n" + ((1..$n | ForEach-Object { "        k = k + $_`n" }) -join "") + "    }`n    Text { onClicked: f() }`n}`n" })
    "props"    = @('chain', { param($n) "G : Item {`n    property int p0: 1`n" + ((1..$n | ForEach-Object { "    property int p${_}: p$($_ - 1) + 1`n" }) -join "") + "    Text { text: `"{p$n}`" }`n}`n" })
    "parens"   = @('nest', { param($n) "G : Item {`n    property int s: " + (Rep "(" $n) + "1" + (Rep ")" $n) + "`n}`n" })
    "unary"    = @('nest', { param($n) "G : Item {`n    property int s: " + (Rep "- " $n) + "1`n}`n" })
    "calls"    = @('nest', { param($n) "G : Item {`n    property real s: " + (Rep "Math.abs(" $n) + "1" + (Rep ")" $n) + "`n}`n" })
    "blocks"   = @('nest', { param($n) "G : Item {`n    function f() {`n" + (Rep "{" $n) + (Rep "}" $n) + "`n    }`n    Text { onClicked: f() }`n}`n" })
    "ifs"      = @('nest', { param($n) "G : Item {`n    property int k: 0`n    function f() {`n" + (Rep "if (k > 0) { " $n) + "k = 1" + (Rep " }" $n) + "`n    }`n    Text { onClicked: f() }`n}`n" })
    "elements" = @('nest', { param($n) "G : Item {`n" + (Rep "Item {`n" $n) + (Rep "}`n" $n) + "}`n" })
    "ifblocks" = @('nest', { param($n) "G : Item {`n    property bool b: true`n" + (Rep "if b { Item {`n" $n) + (Rep "} }`n" $n) + "}`n" })
}

foreach ($name in $makers.Keys) {
    $kind, $make = $makers[$name]
    $sizes = if ($kind -eq 'chain') { 100, 130, 390, 1600, 5000, 6000 } else { 25, 50, 90, 150, 400, 1600 }
    $line = "{0,-9} {1,-5}" -f $name, $kind
    foreach ($n in $sizes) {
        $f = Join-Path $gen "depth_${name}_$n.dil"
        [IO.File]::WriteAllText($f, (& $make $n))
        & $Dilc $f -o $out *> $null
        $code = $LASTEXITCODE
        $what = if ($code -eq 0) { "ok" } elseif ($code -eq 1) { "err" } elseif ($code -eq -1073741571) { "STACK" } else { "x$code" }
        $cpp = Join-Path $out "depth_${name}_$n.dil.cpp"
        if ($what -eq "ok" -and $cxx) {
            & $cxx --target=aarch64-linux-android24 -fsyntax-only -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-function "-I$root" "-I$out" $cpp *> $null
            if ($LASTEXITCODE -ne 0) { $what = "CXX(clang)" }
        }
        if ($what -eq "ok" -and $vcvars) {
            $said = cmd /c "`"$vcvars`" >nul 2>&1 && cl /nologo /Zs /std:c++17 /utf-8 /EHsc /I`"$root`" /I`"$out`" `"$cpp`" 2>&1" | Out-String
            if ($said -match "error") { $what = "CXX(msvc)" }
        }
        $line += "  ${n}:$what"
    }
    $line
}
exit 0
