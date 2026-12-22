<#
.SYNOPSIS
    Builds tests\qry-core\qryapp, the smallest app that declares queries.

.DESCRIPTION
    The build check the host-side suites cannot do: a real cross-compile and a
    real link, so that `QUERIES` in dil_android_app(), dil_add_queries(), the
    .qry codegen (with dilc's own SQLite, built by the nested CMake project),
    dil::sql::qry in the dil_sql archive and the preview's copy of all of it are
    exercised as an app actually uses them.

    Then it reads the symbols out of the unstripped libmain.so to check the
    promise that a .qry costs only the app that names one: qryapp links the
    query runtime, and samples\sql -- an app that uses dil::sql by hand and
    names no .qry -- links none of it.

    -Install also puts qryapp on the phone and runs it (adb logcat -s qryapp).

.EXAMPLE
    .\tests\qry-core\qry-app-build.ps1
    .\tests\qry-core\qry-app-build.ps1 -Install -Serial <serial>
#>
[CmdletBinding()]
param([switch] $Install, [string] $Serial = $env:ANDROID_SERIAL, [string] $Abi = 'arm64-v8a')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

& (Join-Path $root 'build.ps1') -Project (Join-Path $root 'tests\qry-core\qryapp') -Abi $Abi
if ($LASTEXITCODE) { throw 'qryapp did not build' }
& (Join-Path $root 'build.ps1') -Project (Join-Path $root 'samples\sql') -Abi $Abi
if ($LASTEXITCODE) { throw 'samples\sql did not build' }

$nm = Get-ChildItem "$env:LOCALAPPDATA\Android\Sdk\ndk\*\toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-nm.exe" |
      Select-Object -First 1
if (-not $nm) { 'llvm-nm not found; skipping the symbol check'; exit 0 }

function Count-Symbols($app, $pattern) {
    $so = Join-Path $root "build\$Abi-$app\libmain.so"
    (& $nm.FullName --defined-only $so 2>$null | Select-String -Pattern $pattern | Measure-Object).Count
}

# dil::sql::qry -- _ZN3dil3sql3qry...
$with    = Count-Symbols 'qryapp' '3dil3sql3qry'
$without = Count-Symbols 'sql'    '3dil3sql3qry'
$plain   = Count-Symbols 'sql'    '3dil3sql8Database'

"dil::sql::qry linked into qryapp (want > 0):   $with"
"dil::sql::qry linked into samples\sql (want 0): $without"
"dil::sql itself in samples\sql (want > 0):     $plain"

if ($with -eq 0)    { throw 'qryapp does not link the query runtime' }
if ($without -ne 0) { throw 'an app that names no .qry links the query runtime' }
if ($plain -eq 0)   { throw 'the symbol check is looking at the wrong thing: dil::sql is not in samples\sql' }

if ($Install) {
    adb -s $Serial install -r (Join-Path $root 'out\qryapp.apk')
    if ($LASTEXITCODE) { throw 'adb install failed' }
    adb -s $Serial logcat -c
    adb -s $Serial shell input keyevent KEYCODE_WAKEUP
    adb -s $Serial shell am start -n com.example.dil.qryapp/android.app.NativeActivity
    Start-Sleep -Seconds 4
    adb -s $Serial logcat -d -s qryapp
}

'ok'
