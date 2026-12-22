# Stage 6, part 3: build.ps1 builds a sample as well as the demo.
#
#   .\build.ps1 samples\notes [-Install]   ->  out\notes.apk, com.example.dil.notes
#
# Each app gets its own build directory (build\<abi> for the demo,
# build\<abi>-<sample> for a sample), its own APK and its own package, so the
# two can be installed side by side.
#
# Run from the repository root:  python tests/runtime-platform/patch_stage6_build.py
import sys, os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import edit_util

SRC = 'build.ps1'

EDITS = [
    # ---- help ----
    ('''.SYNOPSIS
    Builds the DIL demo APK without Gradle.

.DESCRIPTION
    cmake/ninja -> llvm-strip -> aapt2 link -> inject lib/<abi>/libmain.so
    -> zipalign -> apksigner. Produces out\\dilmin.apk.

.EXAMPLE
    .\\build.ps1
''',
     '''.SYNOPSIS
    Builds a DIL app's APK without Gradle: the demo, or a sample.

.DESCRIPTION
    cmake/ninja -> llvm-strip -> aapt2 link -> inject lib/<abi>/libmain.so
    -> zipalign -> apksigner. Produces out\\dilmin.apk, or with -Sample <name>
    out\\<name>.apk from samples\\<name>\\, packaged as com.example.dil.<name> so
    it installs beside the demo.

.EXAMPLE
    .\\build.ps1
    .\\build.ps1 samples\notes -Install
'''),

    # ---- the parameter ----
    ('''    [switch] $Clean,
    [switch] $Install,
''',
     '''    [switch] $Clean,
    [switch] $Install,

    # A sample under samples\\ instead of the demo: samples\\<name>\\<name>.dil
    # and whatever else is in that directory. Written entirely in DIL, it has no
    # C++ of its own and runs on the same host as the demo.
    [string] $Sample = '',
'''),

    # ---- build directory and DIL_APP ----
    ('''$build = Join-Path $root "build\\$Abi"
''',
     '''if ($Sample -and -not (Test-Path (Join-Path $root "samples\\$Sample\\$Sample.dil"))) {
    throw "no sample '$Sample': there is no samples\\$Sample\\$Sample.dil"
}
$app     = if ($Sample) { $Sample } else { 'demo' }
$build   = Join-Path $root $(if ($Sample) { "build\\$Abi-$Sample" } else { "build\\$Abi" })
$apkName = if ($Sample) { "$Sample.apk" } else { 'dilmin.apk' }
$package = if ($Sample) { "com.example.dil.$Sample" } else { 'com.example.dilmin' }
$label   = if ($Sample) { (Get-Culture).TextInfo.ToTitleCase($Sample) } else { 'DIL Min' }
'''),

    ('''    "-DCMAKE_BUILD_TYPE=MinSizeRel" `
''',
     '''    "-DCMAKE_BUILD_TYPE=MinSizeRel" `
    "-DDIL_APP=$app" `
'''),

    # ---- the APK's name, package and label ----
    ('''$apk        = Join-Path $out 'dilmin.apk'
''',
     '''$apk        = Join-Path $out $apkName
'''),

    ('''& $aapt2 link -o $apkRaw -I $androidJar `
    --manifest (Join-Path $root 'AndroidManifest.xml') `
''',
     '''# One manifest for every app: a sample gets its own package, so it installs
# beside the demo, and its own name under its icon.
$manifest = Join-Path $root 'AndroidManifest.xml'
if ($Sample) {
    $manifest = Join-Path $build 'AndroidManifest.xml'
    (Get-Content (Join-Path $root 'AndroidManifest.xml') -Raw).
        Replace('package="com.example.dilmin"', "package=`"$package`"").
        Replace('android:label="DIL Min"', "android:label=`"$label`"") |
        Set-Content -NoNewline -Encoding utf8 $manifest
}

& $aapt2 link -o $apkRaw -I $androidJar `
    --manifest $manifest `
'''),

    ('''    & $adb @target shell am start -n com.example.dilmin/android.app.NativeActivity
''',
     '''    & $adb @target shell am start -n "$package/android.app.NativeActivity"
'''),
]


def main():
    s, crlf = edit_util.read(SRC)
    for old, new in EDITS:
        assert s.count(old) == 1, ('not found once', old[:70])
        s = s.replace(old, new, 1)
    edit_util.write(SRC, s, crlf)
    print('build.ps1 patched')


if __name__ == '__main__':
    main()
