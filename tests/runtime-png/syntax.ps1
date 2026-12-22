# A syntax-only pass over dilc and the runtime, without building anything.
#
#   tests\runtime-png\syntax.ps1
#
# Much faster than a real build, and catches the great majority of what a build
# would: /Zs parses and type-checks and stops before code generation.
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$imgui = "$root\third_party\imgui"

$compiler = @('dil_lexer', 'dil_parser', 'dil_sema', 'dil_emit', 'dil_main') |
            ForEach-Object { "$root\dil\compiler\$_.cpp" }
$runtime  = @('dil', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_timer', 'dil_png', 'dil_image', 'dil_anim', 'dil_created', 'dil_signal', 'dil_view') |
            ForEach-Object { "$root\dil\runtime\$_.cpp" }
$support  = @("$root\dil\support\dil_desktop.cpp")

$cmds = @(
    "cl /nologo /Zs /std:c++17 /EHsc /W4 /permissive- /utf-8 /I$root " + ($compiler -join ' '),
    "cl /nologo /Zs /std:c++17 /EHsc /W4 /permissive- /utf-8 /DDIL_PREVIEW /I$root /I$imgui /I$imgui\backends " +
        (($runtime + $support) -join ' ')
)

# Through a .bat rather than a nested `cmd /c "..."`: cmd's rule for which
# quotes it strips from such a string is not worth reasoning about.
$bat = Join-Path ([System.IO.Path]::GetTempPath()) 'dil-syntax.bat'

$failed = 0
foreach ($c in $cmds) {
    Set-Content -Path $bat -Encoding ASCII -Value @(
        '@echo off',
        "call `"$vcvars`" >nul 2>&1",
        $c)
    $out = & cmd /c $bat 2>&1
    $out | ForEach-Object { "$_" }
    if ($LASTEXITCODE -ne 0) { $failed = 1 }
}
Remove-Item $bat -ErrorAction SilentlyContinue
exit $failed
