<#
.SYNOPSIS
    Builds tools\docs-guides\release\shipdemo the way docs/RELEASE.md says to ship
    an app, and checks what came out. No device is touched.

.DESCRIPTION
    1. A release APK and App Bundle signed with a throwaway "upload" key made
       here (test-upload.keystore, NOT a real key), through DIL_KEYSTORE.
    2. apksigner verify + the certificate it was signed with.
    3. aapt2 dump badging: versionName/versionCode, targetSdk, the icon.
    4. bundletool validate on the .aab.
    5. The GNU build id of the unstripped libmain.so and of the APK's copy (the same).
    6. The TRANSLATIONS catalogs dil_app() compiled.
    7. The Windows exe and zip (-Platform windows).

.EXAMPLE
    .\tools\docs-guides\release\verify.ps1
    .\tools\docs-guides\release\verify.ps1 -SkipWindows
    .\tools\docs-guides\release\verify.ps1 -SkipWindows -TargetSdk 35
#>
[CmdletBinding()]
param(
    [switch] $SkipAndroid,
    [switch] $SkipWindows,
    # Passed to build.ps1 -TargetSdk (0: the project's TARGET_SDK, else the newest).
    [int] $TargetSdk = 0
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..\..')).Path
$project = Join-Path $here 'shipdemo'
$outRel = 'build\docs-release-out'
$out = Join-Path $root $outRel

$sdk = $env:ANDROID_SDK_ROOT
if (-not $sdk) { $sdk = $env:ANDROID_HOME }
if (-not $sdk) { $sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$bt = Get-ChildItem (Join-Path $sdk 'build-tools') -Directory | Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } | Select-Object -Last 1
$aapt2 = Join-Path $bt.FullName 'aapt2.exe'
$apksigner = Join-Path $bt.FullName 'apksigner.bat'

if (-not $SkipAndroid) {
    # A throwaway key, so the DIL_KEYSTORE path is exercised without a real one.
    $ks = Join-Path $here 'test-upload.keystore'
    if (-not (Test-Path $ks)) {
        $keytool = @("$env:JAVA_HOME\bin\keytool.exe",
                     "$env:LOCALAPPDATA\Programs\Android Studio\jbr\bin\keytool.exe",
                     'C:\Program Files\Android\Android Studio\jbr\bin\keytool.exe') |
            Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
        if (-not $keytool) { $keytool = (Get-Command keytool).Source }
        & $keytool -genkeypair -keystore $ks -storepass testpass -keypass testpass -alias upload `
            -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=shipdemo test upload key,O=Example,C=US'
        if ($LASTEXITCODE) { throw 'keytool failed' }
    }
    $env:DIL_KEYSTORE = $ks; $env:DIL_KEY_ALIAS = 'upload'; $env:DIL_STORE_PASS = 'testpass'; $env:DIL_KEY_PASS = 'testpass'
    if (-not $env:BUNDLETOOL_JAR) {
        $j = Join-Path $root 'build\tools\bundletool-all-1.18.3.jar'
        if (Test-Path $j) { $env:BUNDLETOOL_JAR = $j }
    }
    try {
        & (Join-Path $root 'build.ps1') -Project $project -Aab -OutDir $outRel -TargetSdk $TargetSdk
        if ($LASTEXITCODE) { throw "build.ps1 exit $LASTEXITCODE" }
    } finally {
        Remove-Item Env:DIL_KEYSTORE, Env:DIL_KEY_ALIAS, Env:DIL_STORE_PASS, Env:DIL_KEY_PASS -ErrorAction SilentlyContinue
    }

    $apk = Join-Path $out 'shipdemo.apk'
    Write-Host ''
    Write-Host '--- apksigner verify --print-certs'
    & $apksigner verify --verbose --print-certs $apk | Select-String 'Verified using|Signer #1 certificate DN|Number of signers'
    Write-Host '--- aapt2 dump badging'
    & $aapt2 dump badging $apk | Select-String "^package:|sdkVersion|targetSdkVersion|application-icon-640|application-label:|native-code"
    Write-Host '--- APK entries'
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $z = [IO.Compression.ZipFile]::OpenRead($apk)
    try { $z.Entries | ForEach-Object { '{0,-48} {1,10:N0} {2,10:N0}' -f $_.FullName, $_.CompressedLength, $_.Length } } finally { $z.Dispose() }

    $aab = Join-Path $out 'shipdemo.aab'
    $java = Get-ChildItem @("$env:JAVA_HOME\bin\java.exe", "$env:LOCALAPPDATA\Programs\Android Studio\jbr\bin\java.exe",
                            'C:\Program Files\Android\Android Studio\jbr\bin\java.exe') -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($java -and $env:BUNDLETOOL_JAR -and (Test-Path $aab)) {
        Write-Host '--- bundletool validate'
        & $java.FullName -jar $env:BUNDLETOOL_JAR validate "--bundle=$aab" | Select-Object -First 30
    }
    $sym = Join-Path $out 'shipdemo-native-debug-symbols.zip'
    if (Test-Path $sym) {
        $z = [IO.Compression.ZipFile]::OpenRead($sym)
        try { $z.Entries | ForEach-Object { 'symbols: {0} {1:N0}' -f $_.FullName, $_.Length } } finally { $z.Dispose() }
    }

    # The build id Play pairs a crash with the symbols by: the unstripped library's and the
    # APK's stripped copy's must be the same.
    $ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object Name | Select-Object -Last 1
    $readelf = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-readelf.exe'
    $unstripped = Join-Path $root 'build\arm64-v8a-shipdemo\libmain.so'
    $tmp = Join-Path $out 'apk-libmain'
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $tmp | Out-Null
    $z = [IO.Compression.ZipFile]::OpenRead($apk)
    try {
        $e = $z.GetEntry('lib/arm64-v8a/libmain.so')
        [IO.Compression.ZipFileExtensions]::ExtractToFile($e, (Join-Path $tmp 'libmain.so'), $true)
    } finally { $z.Dispose() }
    $idA = (& $readelf -n $unstripped | Select-String 'Build ID:') -replace '.*Build ID:\s*', ''
    $idB = (& $readelf -n (Join-Path $tmp 'libmain.so') | Select-String 'Build ID:') -replace '.*Build ID:\s*', ''
    Write-Host "--- build id: unstripped '$idA', in the APK '$idB' $(if ($idA -and $idA -eq $idB) { '(same)' } else { '(MISMATCH or missing)' })"

    Write-Host '--- TRANSLATIONS catalogs'
    Get-ChildItem (Join-Path $root 'build\arm64-v8a-shipdemo\gen\catalogs') -Filter '*.catalog.cpp' -ErrorAction SilentlyContinue |
        ForEach-Object { "catalog: $($_.Name) $('{0:N0}' -f $_.Length)" }
}

if (-not $SkipWindows) {
    & (Join-Path $root 'build.ps1') -Project $project -Platform windows -OutDir $outRel
    if ($LASTEXITCODE) { throw "windows build exit $LASTEXITCODE" }
    $exe = Join-Path $out 'shipdemo-win64\shipdemo.exe'
    $vi = (Get-Item $exe).VersionInfo
    Write-Host ''
    Write-Host "--- version resource: $($vi.ProductName) $($vi.ProductVersion) / file $($vi.FileVersion) / $($vi.CompanyName)"
}
