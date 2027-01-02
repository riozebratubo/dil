<#
.SYNOPSIS
    The dil command-line tool (dil/cli), for tests\dil-test.ps1: --create, --add-db, --from-skeleton, --set-dil-root, --list,
    --install, --install-local.

.DESCRIPTION
    Works in build\dil-cli-test-<part>, never in C:\DIL, this repository's tags or the network:

      * the tool, built into its cmake\ there;
      * --create: every file, the names in them, no @WORD@ left, nothing written over a folder in use, the
        names it refuses; --add-db; --from-skeleton from a small app written here, and from samples\habits;
        dil-root.txt only for an app whose folder does not lead up to the checkout;
      * --list over a made-up DIL_HOME, in version order;
      * --install and --install-local's refusals, with a throwaway repository for GitHub's (DIL_GITHUB_REPO);
      * (-Part installs) the two installs, side by side: the working tree as 9.8.7.6 and the throwaway
        repository's tag, each with its dilc built and saying its version, and the checkout's own index,
        tags and dil_version.h as they were; a few minutes;
      * (-Part apps) the apps --create makes, plain, with a database and from samples\habits, built for
        Windows through their own build.ps1.

.EXAMPLE
    .\tests\dil-cli\cli-test.ps1 -Part quick
    .\tests\dil-cli\cli-test.ps1
#>
param(
    [switch] $Quiet,
    # quick: no installs, no apps built. installs, apps: the quick ones and that half; each part has a
    # work folder of its own, so the two can run at the same time.
    [ValidateSet('all', 'quick', 'installs', 'apps')] [string] $Part = 'all'
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$work = Join-Path $repo "build\dil-cli-test-$Part"
$cm   = Join-Path $work 'cmake'
if (Test-Path $work) {
    Get-ChildItem $work -Force | Where-Object { $_.Name -ne 'cmake' } | Remove-Item -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $work | Out-Null

$script:passed = 0
$script:failed = 0
function Check([string] $what, [bool] $ok, [string] $detail = '') {
    if ($ok) {
        $script:passed++
        if (-not $Quiet) { Write-Host "PASS   : $what" }
    } else {
        $script:failed++
        Write-Host "FAIL   : $what $detail"
    }
}
function Write-Text([string] $path, [string] $text) {
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $path) | Out-Null
    [IO.File]::WriteAllText($path, $text, (New-Object Text.UTF8Encoding $false))
}
function Read-Text([string] $path) {
    if (Test-Path -LiteralPath $path) { return [IO.File]::ReadAllText($path) }
    return ''
}

$vs = & (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe') -latest -products * -property installationPath
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
& $cmake -S (Join-Path $repo 'dil\cli') -B $cm -A x64 | Out-Null
$log = (& $cmake --build $cm --config Release -- /nologo /verbosity:minimal 2>&1 | ForEach-Object { "$_" }) -join "`n"
if ($LASTEXITCODE) { Write-Host $log; Write-Host '1 passed, 1 failed'; exit 1 }
$dil = Join-Path $cm 'Release\dil.exe'

# dil with these arguments: its exit code, and what it said with the line breaks flattened.
[Console]::OutputEncoding = New-Object Text.UTF8Encoding $false
function Dil {
    $ErrorActionPreference = 'Continue'   # 5.1 makes an error of each stderr line
    $said = (& $dil @args 2>&1 | ForEach-Object { "$_" }) -join "`n"
    return @{ Code = $LASTEXITCODE; Said = ($said -replace '\s+', ' ') }
}

$version = ([regex]'#define DIL_VERSION_STRING "([^"]+)"').Match((Read-Text (Join-Path $repo 'dil\dil_version.h'))).Groups[1].Value
$names = 'DIL_HOME', 'DIL_ROOT', 'DIL_ROOT_SET_BY_SCRIPT', 'DIL_GITHUB_REPO', 'DIL_INSTALL_REPO', 'DIL_SKELETON', 'DIL_LOCAL'
$saved = @{}
foreach ($n in $names) { $saved[$n] = [Environment]::GetEnvironmentVariable($n); [Environment]::SetEnvironmentVariable($n, $null) }
$away = Join-Path ([IO.Path]::GetTempPath()) "dil-cli-test-$PID"
Push-Location $work
try {
    $r = Dil --version
    Check '--version' ($r.Code -eq 0 -and $r.Said -eq "dil $version") $r.Said

    foreach ($a in @('--help'), @('--create'), @('--create', '--help')) {
        $r = Dil @a
        $gone = '--add-db', '--from-skeleton', '--name', '--id', '--dil' | Where-Object { -not $r.Said.Contains(" $_ ") }
        Check "dil $($a -join ' '): lists --create's options" (-not $gone -and $r.Code -eq $(if ($a[-1] -eq '--help') { 0 } else { 2 })) "$($r.Code) $gone"
    }

    # --- --create -------------------------------------------------------------------------------------
    $r = Dil --create clitplain
    $app = Join-Path $work 'clitplain'
    Check '--create' ($r.Code -eq 0) $r.Said
    $want = '.gitattributes', '.gitignore', 'AndroidManifest.xml', 'CMakeLists.txt', 'IosManifest.json', 'LinuxManifest.json',
            'MacManifest.json', 'Manifest.json', 'README.md', 'WindowsManifest.json', 'build.bat', 'build.ps1', 'build.sh',
            'find-dil.cmake', 'main.cpp', 'ui\main.dil'
    $has = @(Get-ChildItem $app -Recurse -File -Force | ForEach-Object { $_.FullName.Substring($app.Length + 1) })
    Check '...its files, and no dil-root.txt inside the checkout' (-not (Compare-Object $want $has)) ($has -join ' ')
    $m = Read-Text (Join-Path $app 'Manifest.json') | ConvertFrom-Json
    Check '...local DIL, every platform' ($m.dil -eq 'local' -and ($m.platforms -join ' ') -eq 'android windows linux macos ios')
    Check '...named after the folder' ($m.name -eq 'Clitplain' -and $m.id -eq 'com.example.clitplain')
    Check '...build.sh with LF, build.bat with CRLF' (-not (Read-Text "$app\build.sh").Contains("`r") -and
        ((Read-Text "$app\build.bat") -replace "`r`n", '').Contains("`n") -eq $false)
    Check '...build.ps1 parses' ($null -ne [scriptblock]::Create((Read-Text "$app\build.ps1")))

    $title = 'Minhas anota' + [char]0xE7 + [char]0xF5 + 'es'
    $r = Dil --create Clit-Notes --name $title --id org.example.notes --dil 1.0 --add-db
    $app = Join-Path $work 'Clit-Notes'
    Check '--create with every option' ($r.Code -eq 0) $r.Said
    $m = Read-Text (Join-Path $app 'Manifest.json') | ConvertFrom-Json
    Check '...the title, the id, the version' ($m.name -ceq $title -and $m.id -eq 'org.example.notes' -and $m.dil -eq '1.0') "$($m.name) $($m.id) $($m.dil)"
    Check '...Android has the id' ((Read-Text "$app\AndroidManifest.xml").Contains('package="org.example.notes"'))
    Check '...a folder with other characters: the build scripts are told the name' ((Read-Text "$app\CMakeLists.txt") -match '(?m)^set\(DIL_APP_NAME clitnotes\)')
    Check '--add-db: the queries and who runs them' ((Test-Path "$app\src\store.qry") -and (Test-Path "$app\src\store.cpp") -and
        (Read-Text "$app\CMakeLists.txt").Contains('QUERIES') -and (Read-Text "$app\ui\main.dil").Contains('Store.notes'))
    $left = Get-ChildItem $work -Recurse -File -Force -Include *.* | Where-Object { $_.FullName -notlike "$cm*" } |
        Select-String -Pattern '@(SLUG|TITLE|ID|DIL)@' -List
    Check 'no template word left anywhere' (-not $left) "$left"

    $r = Dil --create clitplain
    Check 'a folder in use: refused' ($r.Code -eq 1 -and $r.Said -match 'not an empty folder; nothing was written') $r.Said
    New-Item -ItemType Directory 'clitempty' | Out-Null
    $r = Dil --create clitempty
    Check 'an empty folder: used' ($r.Code -eq 0 -and (Test-Path 'clitempty\main.cpp')) $r.Said
    foreach ($bad in @(@('class'), @('9lives'), @('a+b'), @('ok1', '--id', 'notdotted'), @('ok1', '--id', 'org.new.app'),
                       @('ok1', '--name', 'a<b'), @('ok1', '--dil', 'v1'), @('ok1', '--force'), @('ok1', '--list'), @('ok1', '--nonsense'))) {
        $r = Dil --create @bad
        Check "refused: --create $($bad -join ' ')" ($r.Code -eq 2 -and -not (Test-Path $bad[0])) "$($r.Code) $($r.Said)"
    }
    $r = Dil --add-db
    Check '--add-db alone: says what it goes with' ($r.Code -eq 2 -and $r.Said -match 'nothing to do') $r.Said

    # Outside the checkout's folders: dil-root.txt names it, and build.ps1 finds it there.
    $r = Dil --create (Join-Path $away 'clitaway')
    Check 'an app elsewhere: dil-root.txt names the checkout' ($r.Code -eq 0 -and (Read-Text "$away\clitaway\dil-root.txt").Contains($repo)) $r.Said

    # --- --from-skeleton ------------------------------------------------------------------------------
    $sk = Join-Path $work 'oldskel'
    Write-Text "$sk\Manifest.json" '{ "version": "2.0.0", "dil": "1.0.0", "platforms": ["windows"], "name": "Old Skeleton", "id": "org.old.oldskel" }'
    Write-Text "$sk\WindowsManifest.json" '{ "id": "oldskel" }'
    Write-Text "$sk\AndroidManifest.xml" '<manifest package="org.old.oldskel"/>'
    Write-Text "$sk\CMakeLists.txt" ("cmake_minimum_required(VERSION 3.22)`nfind_file(FIND_DIL find-dil.cmake PATHS `${DIL_ROOT} ..`n" +
        "          PATH_SUFFIXES dil REQUIRED)`ninclude(`${FIND_DIL})`nproject(oldskel CXX C)`ninclude(`${DIL_DIR}/CMakeLists.txt)`n" +
        "dil_app(SOURCES main.cpp DIL `${CMAKE_CURRENT_SOURCE_DIR}/ui/oldskel.dil)`n")
    Write-Text "$sk\main.cpp" "#include `"oldskel.dil.h`"`nnamespace oldskel_x {}`nint oldskel();`n"
    Write-Text "$sk\ui\oldskel.dil" "Oldskel : Item { property string t: `"Old Skeleton`" }`n"
    Write-Text "$sk\build\junk.txt" 'junk'
    [IO.File]::WriteAllBytes("$sk\icon.png", [byte[]](0x89, 0x50, 0, 0x0D, 0x0A, 0x1A, 0x0A, 255, 111))
    $r = Dil --create clitskel --name 'New One' --from-skeleton oldskel
    $app = Join-Path $work 'clitskel'
    Check '--from-skeleton' ($r.Code -eq 0) $r.Said
    $m = Read-Text "$app\Manifest.json" | ConvertFrom-Json
    Check '...new names, local DIL, the rest of the manifest kept' ($m.name -eq 'New One' -and $m.id -eq 'com.example.clitskel' -and
        $m.dil -eq 'local' -and $m.version -eq '2.0.0') "$($m.name) $($m.id) $($m.dil)"
    Check '...files named after the app renamed, with what names them' ((Test-Path "$app\ui\clitskel.dil") -and
        (Read-Text "$app\main.cpp") -eq "#include `"clitskel.dil.h`"`nnamespace oldskel_x {}`nint clitskel();`n") (Read-Text "$app\main.cpp")
    Check '...the title in a screen; the component as it was' ((Read-Text "$app\ui\clitskel.dil") -eq "Oldskel : Item { property string t: `"New One`" }`n")
    $c = Read-Text "$app\CMakeLists.txt"
    Check '...finds DIL with its own find-dil.cmake' ((Test-Path "$app\find-dil.cmake") -and $c -notmatch 'find_file' -and
        ([regex]::Matches($c, 'find-dil\.cmake')).Count -eq 1) $c
    Check '...pictures byte for byte, build\ left behind' (-not (Test-Path "$app\build") -and
        (Get-FileHash "$app\icon.png").Hash -eq (Get-FileHash "$sk\icon.png").Hash)
    $r = Dil --create clitskel2 --from-skeleton oldskel --add-db
    Check '--add-db over a skeleton with no database: refused, nothing written' ($r.Code -eq 1 -and -not (Test-Path 'clitskel2')) $r.Said
    $env:DIL_SKELETON = $sk
    $r = Dil --create clitskel3 --from-skeleton
    Check '--from-skeleton alone: DIL_SKELETON' ($r.Code -eq 0 -and (Test-Path 'clitskel3\ui\clitskel3.dil')) $r.Said
    $env:DIL_SKELETON = $null
    Write-Text "$work\sub\dil-skeleton.txt" "# the skeleton`n../oldskel`n"
    Push-Location sub
    $r = Dil --create ../clitskel4 --from-skeleton
    Pop-Location
    Check '--from-skeleton alone: the nearest dil-skeleton.txt' ($r.Code -eq 0 -and (Test-Path 'clitskel4\ui\clitskel4.dil')) $r.Said
    $r = Dil --create clitown --from-skeleton --name 'My Own' --id org.example.clitown
    $left = Get-ChildItem clitown -Recurse -File | Where-Object { $_.Extension -notin '.png', '.ttf' } | Select-String 'appskeleton|App Skeleton'
    Check "--from-skeleton alone: DIL's own, renamed all through" ($r.Code -eq 0 -and -not $left -and (Test-Path 'clitown\ui\fonts\LICENSE-Apache-2.0.txt')) "$($r.Said) $left"
    $r = Dil --create clithabits --from-skeleton (Join-Path $repo 'samples\habits') --add-db
    Check '--from-skeleton a sample' ($r.Code -eq 0 -and $r.Said -match 'has a database already') $r.Said

    # --- --set-dil-root: into a registry key of the test's own, never the user's variables ------------------
    $key = "Software\dil-cli-test-$PID"
    $env:DIL_CLI_ENV_KEY = $key
    $real = [Environment]::GetEnvironmentVariable('DIL_ROOT', 'User')
    try {
        $env:DIL_ROOT = Join-Path $work 'nowhere'   # a stale one does not stop it from being replaced
        foreach ($flag in '--set-dil-root', '-set-dil-root') {
            $r = Dil $flag
            Check "$flag`: this checkout" ($r.Code -eq 0 -and (Get-ItemProperty "HKCU:\$key").DIL_ROOT -eq $repo) $r.Said
            Remove-ItemProperty "HKCU:\$key" DIL_ROOT -ErrorAction SilentlyContinue
        }
        $odd = Join-Path $work ('d' + [char]0xED + "l's copy")
        Write-Text "$odd\dil-use.cmake" ''
        Write-Text "$odd\dil\CMakeLists.txt" ''
        $r = Dil --set-dil-root $odd
        Check '--set-dil-root <folder>: kept as typed' ($r.Code -eq 0 -and (Get-ItemProperty "HKCU:\$key").DIL_ROOT -ceq $odd) $r.Said
        $r = Dil --set-dil-root $work
        Check '--set-dil-root: not a checkout, left as it was' ($r.Code -eq 1 -and (Get-ItemProperty "HKCU:\$key").DIL_ROOT -ceq $odd) $r.Said
        Check "...the user's own DIL_ROOT untouched" ([Environment]::GetEnvironmentVariable('DIL_ROOT', 'User') -eq $real)
    } finally {
        $env:DIL_ROOT = $null
        $env:DIL_CLI_ENV_KEY = $null
        Remove-Item "HKCU:\$key" -Recurse -ErrorAction SilentlyContinue
    }

    # --- --list ---------------------------------------------------------------------------------------
    $env:DIL_HOME = Join-Path $work 'home-list'
    $r = Dil --list
    Check '--list: nothing installed' ($r.Code -eq 0 -and $r.Said -match 'no DIL versions installed') $r.Said
    foreach ($v in '1.2.10', '1.2.9', '1.10.0.1') {
        Write-Text "$env:DIL_HOME\$v\installed.txt" "version $v`ncommit 0123456789abcdef`ninstalled 2026-01-02T03:04:05`nfrom D:/somewhere`n"
    }
    Write-Text "$env:DIL_HOME\1.3.0\installed.txt" "version 1.3.0`ncommit 0123456789abcdef`ninstalled 2026-01-02T03:04:05`nfrom D:/here`nsource local`nchanged yes`n"
    New-Item -ItemType Directory "$env:DIL_HOME\2.0.0", "$env:DIL_HOME\junk" | Out-Null
    $r = Dil --list
    Check '--list: in version order, where each is from, a half-made one' ($r.Said -match (
        '1\.2\.9 2026-01-02 012345678 D:/somewhere 1\.2\.10 .* 1\.3\.0 .* the files of D:/here, with uncommitted changes 1\.10\.0\.1 .* 2\.0\.0 incomplete') -and
        $r.Said -notmatch 'junk') $r.Said

    # --- installing: the refusals -----------------------------------------------------------------------
    # "GitHub": a repository with the working tree's dil/ and install scripts, tagged with its version.
    $gh = Join-Path $work 'github'
    New-Item -ItemType Directory $gh | Out-Null
    foreach ($f in @(git -C $repo ls-files -co --exclude-standard -- dil LICENSE build.ps1 dil-use.cmake dil-install.cmake dil-install.ps1)) {
        $src = Join-Path $repo $f
        if (-not (Test-Path -LiteralPath $src -PathType Leaf)) { continue }
        $dst = Join-Path $gh $f
        [IO.Directory]::CreateDirectory((Split-Path -Parent $dst)) | Out-Null
        [IO.File]::Copy($src, $dst, $true)
    }
    $ErrorActionPreference = 'Continue'
    git -C $gh init -q 2>&1 | Out-Null
    git -C $gh add -A 2>&1 | Out-Null
    git -C $gh -c user.name=cli-test -c user.email=cli-test@example.invalid commit -q -m 'dil/ for cli-test' 2>&1 | Out-Null
    foreach ($t in $version, '0.5.0', 'v3.0.0') { git -C $gh tag $t 2>&1 | Out-Null }
    $ErrorActionPreference = 'Stop'
    $env:DIL_GITHUB_REPO = $gh
    $inst = Join-Path $work 'home'
    $env:DIL_HOME = $inst
    $r = Dil --install 7.7.7.7
    Check '--install: a version GitHub does not have, and the ones it has' ($r.Code -ne 0 -and $r.Said -match 'no such version' -and
        $r.Said -match ([regex]::Escape("It has: 0.5.0, $version."))) $r.Said
    $env:DIL_GITHUB_REPO = Join-Path $work 'nowhere'
    $r = Dil --install $version
    Check '--install: a repository that does not answer' ($r.Code -ne 0 -and $r.Said -match 'could not read the versions') $r.Said
    $env:DIL_GITHUB_REPO = $gh
    foreach ($bad in 'v1.0.0', '1.02') {
        $r = Dil --install $bad
        Check "--install $bad`: refused" ($r.Code -eq 2) $r.Said
    }
    $r = Dil --install-local 1.0
    Check '--install-local: a whole version only' ($r.Code -eq 2) $r.Said
    $r = Dil --install-local 1.0.100
    Check '--install-local: parts under 100' ($r.Code -ne 0 -and $r.Said -match 'under 100') $r.Said
    Write-Text "$inst\9.8.7\installed.txt" "version 9.8.7`ncommit 0`n"
    $r = Dil --install-local 9.8.7
    Check '--install-local: one there already is kept' ($r.Code -ne 0 -and $r.Said -match 'installed already') $r.Said

    if ($Part -in 'all', 'installs') {
        # --- the two installs, side by side -------------------------------------------------------------
        $before = (git -C $repo status --porcelain) -join "`n"
        $index = (git -C $repo ls-files -s | Out-String).GetHashCode()
        $tags = (git -C $repo tag -l) -join ' '
        $runs = foreach ($a in @(@('--install-local', '9.8.7.6'), @('--install', $version))) {
            $o = Join-Path $work "install$($a[0]).txt"
            $p = Start-Process -FilePath $dil -ArgumentList $a -PassThru -WindowStyle Hidden -RedirectStandardOutput $o -RedirectStandardError "$o.err"
            [void]$p.Handle   # so ExitCode is there afterwards
            @{ P = $p; Out = $o; Args = $a }
        }
        foreach ($x in $runs) {
            $x.P.WaitForExit()
            $v = $x.Args[1]
            $said = (Read-Text $x.Out) + (Read-Text "$($x.Out).err")
            Check "$($x.Args -join ' ')" ($x.P.ExitCode -eq 0) $said
            $dilc = "$inst\$v\build\dilc\bin\dilc.exe"
            $says = if (Test-Path $dilc) { (& $dilc --version | Out-String).Trim() } else { '<no dilc>' }
            Check '...its dilc says the version' ($says -eq "dilc $v") $says
        }
        $mark = (Read-Text "$inst\9.8.7.6\installed.txt") -replace "`r", ''
        Check '...the local one: says so, and the commit it was on' ($mark -match '(?m)^source local$' -and $mark -match "commit $(git -C $repo rev-parse HEAD)") $mark
        Check '...with a file not committed yet, if there is one' (Test-Path "$inst\9.8.7.6\dil\cli\dil_cli.cpp")
        $mark = (Read-Text "$inst\$version\installed.txt") -replace "`r", ''
        Check "...GitHub's: says where from" ($mark -match '(?m)^source github$' -and $mark.Contains("from $gh")) $mark
        Check "...the checkout's index and tags as they were" ((git -C $repo ls-files -s | Out-String).GetHashCode() -eq $index -and
            ((git -C $repo tag -l) -join ' ') -eq $tags)
        Check "...its dil_version.h too" ((Read-Text (Join-Path $repo 'dil\dil_version.h')).Contains("`"$version`""))
        if (((git -C $repo status --porcelain) -join "`n") -ne $before) { Write-Host 'note   : files of the checkout changed during the installs (someone at work in it?)' }
        $r = Dil --install $version
        Check '--install again: there already' ($r.Code -eq 0 -and $r.Said -match 'is installed already') $r.Said
        $left = @(Get-ChildItem ([IO.Path]::GetTempPath()) -Directory -Filter 'dil-install-*')
        Check 'no temporary folder left' (-not $left) "$left"

    }
    if ($Part -in 'all', 'apps') {
        # --- the apps build ------------------------------------------------------------------------------
        # One at a time: two configures at once clash in the working tree's dilc build, which they share.
        foreach ($a in 'clitplain', 'Clit-Notes', 'clithabits', 'clitown') {
            $slug = ($a -replace '-', '').ToLowerInvariant()
            $out = Join-Path $repo "out\$slug-win64"
            if (Test-Path $out) { Remove-Item -LiteralPath $out -Recurse -Force }
            $o = Join-Path $work "build-$slug.txt"
            $p = Start-Process -FilePath powershell.exe -PassThru -WindowStyle Hidden -RedirectStandardOutput $o -RedirectStandardError "$o.err" `
                -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$work\$a\build.ps1`" -Platform windows -LocalDil"
            [void]$p.Handle   # so ExitCode is there afterwards
            $p.WaitForExit()
            Check "$a builds for Windows through its build.ps1" ($p.ExitCode -eq 0 -and (Test-Path "$out\$slug.exe")) (
                (Read-Text $o) + (Read-Text "$o.err"))
        }
    }
} finally {
    Pop-Location
    foreach ($n in $names) { [Environment]::SetEnvironmentVariable($n, $saved[$n]) }
    if (Test-Path $away) { Remove-Item $away -Recurse -Force }
}
Write-Host "$script:passed passed, $script:failed failed"
exit ([int]($script:failed -gt 0))
