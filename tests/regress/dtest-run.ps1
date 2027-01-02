<#
.SYNOPSIS
    Builds and runs dil::test screen suites from a folder of tests\regress:
    compiles a probe's .dil and the shipped controls with dilc, builds its .cpp
    against the runtime with cl.exe, and runs it. The shape of controls-1002's
    scripts, with the names as parameters.

.DESCRIPTION
    -Dir/-Dil/-Cpp name one probe, which gets an exe of its own (what each
    suite's own *-dtest.ps1 runs). -Bundle names several, as 'dir|dil|cpp'
    strings, linked into one exe under the name -Name: one link and one process
    for them all instead of one each, which is how tests\dil-test.ps1 runs them
    (tests\harness\bundles.ps1). Each probe's own code compiles with only its
    own gen dir on the include path, so two probes may both have a
    render-probe.dil; their DIL_TEST suites and ui:: classes must differ.

    The runtime, the controls and every probe compile into objects that stay
    (tests\harness\dil-cl.ps1): a second run compiles only what changed. A
    crash in a bundle runs the tests after it again (Invoke-DilTestExe).

.EXAMPLE
    .\tests\regress\dtest-run.ps1 -Dir keys-1004 -Dil keys-1004.dil -Cpp keys_1004_dtest.cpp
    .\tests\regress\dtest-run.ps1 -Name probes -Bundle '..\runtime-layout|zero-size-probe.dil|zero_size_probe_dtest.cpp', ...
#>
[CmdletBinding(DefaultParameterSetName = 'one')]
param(
    [Parameter(Mandatory, ParameterSetName = 'one')] [string] $Dir,
    [Parameter(Mandatory, ParameterSetName = 'one')] [string] $Dil,
    [Parameter(Mandatory, ParameterSetName = 'one')] [string] $Cpp,
    [Parameter(Mandatory, ParameterSetName = 'bundle')] [string] $Name,
    [Parameter(Mandatory, ParameterSetName = 'bundle')] [string[]] $Bundle,
    [string] $Style = 'material',
    # dil_app(... ACCESSIBILITY): dilc keeps Accessible.* and the runtime
    # builds its tree -- for a suite that finds elements by role:/name:.
    [switch] $Accessibility,
    # Direct3D 11 beside OpenGL in the program: DIL_TEST_RENDERER=d3d11 then
    # draws its pictures with it (DIL_TEST_WARP=1: on the software rasteriser),
    # as dil_add_test() does under -DDIL_TEST_D3D11=ON. The backend's shaders
    # are compiled by fxc and the probe's own ShaderEffects by dilc through it.
    [switch] $D3D11,
    # Handed to the exe: filters (Suite/*), -silent, -shuffle...
    [string[]] $TestArgs = @()
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
# One work dir per style: a non-material run would otherwise leave generated
# controls (a focus_ring.dil.cpp) that the next material build trips over.
$styleTag = if ($Style -ne 'material') { "-$Style" } else { '' }
if ($D3D11) { $styleTag += '-d3d11' }
if ($PSCmdlet.ParameterSetName -eq 'one') {
    $Bundle = @("$Dir|$Dil|$Cpp")
    # ...and one per probe: two suites of one folder (text-layout's kern-input and
    # app-font) run side by side in tests\dil-test.ps1, and in one work dir they
    # built over each other and linked each other's generated code.
    $probe = [IO.Path]::GetFileNameWithoutExtension($Dil)
    # The dir's name without '..\' (Windows reads a 'dtest-..' segment as a parent dir).
    # A full path (an app's own folder, outside tests\): its last part names it.
    $dirName = if ([IO.Path]::IsPathRooted($Dir)) { Split-Path $Dir -Leaf } else { $Dir -replace '^(\.\.[\\/])+', '' }
    $work  = Join-Path $root ("build\dtest-" + ($dirName -replace '[\\/]', '-') + "-$probe$styleTag")
    $exe   = Join-Path $work "$probe-dtest.exe"   # not $Dir: '..\x' put it outside $work, shared
} else {
    $work = Join-Path $root "build\dtest-bundle-$Name$styleTag"
    $exe  = Join-Path $work "$Name-dtest.exe"
}
New-Item -ItemType Directory -Force -Path $work | Out-Null

# The canonical dilc (build\dilc); the per-ABI copies go stale.
$dilc = if ($env:DILC) { $env:DILC } else { Join-Path $root 'build\dilc\bin\dilc.exe' }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first (.\build.ps1)" }

$ctlRoot = Join-Path $root 'dil\controls'
# The controls' C++ is generated once per style (and dilc arguments) into
# build\dt-objs, shared with every suite of that style, and its objects with it
# (tests\harness\dil-cl.ps1).
. (Join-Path $root 'tests\harness\dil-cl.ps1')
$extra = @()
if ($Accessibility) { $extra += '--accessibility' }
$ctlGen = Get-DilControls -Dilc $dilc -Style $Style -Extra $extra
# The probes' own ShaderEffects as Direct3D bytecode too; the controls have none.
$fxc = $null
if ($D3D11) {
    $fxc = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\fxc.exe" |
        Sort-Object FullName | Select-Object -Last 1
    if (-not $fxc) { throw 'fxc.exe not found (Windows SDK)' }
    $extra += @('--hlsl-fxc', $fxc.FullName)
}
$ctlCpp = @(Get-ChildItem $ctlGen -Filter '*.cpp' | ForEach-Object { $_.FullName })

# A probe's folder: relative to this one, or full.
function Get-ProbeDir([string] $d) { if ([IO.Path]::IsPathRooted($d)) { $d } else { Join-Path $PSScriptRoot $d } }

# No two probes with one type name of two layouts (dil-cl.ps1's Test-DilBundleNames).
Test-DilBundleNames @($Bundle | ForEach-Object {
    $d, $pDil, $pCpp = $_ -split '\|'
    @{ Suite = $pCpp; Dils = @(Join-Path (Get-ProbeDir $d) $pDil) }
})

# Each probe: its .dil into a gen dir of its own, then its sources with that dir.
$ownSets = @()
foreach ($b in $Bundle) {
    $d, $pDil, $pCpp = $b -split '\|'
    $here = Get-ProbeDir $d
    $gen  = if ($Bundle.Count -eq 1) { Join-Path $work 'gen' } else { Join-Path $work ('gen-' + [IO.Path]::GetFileNameWithoutExtension($pDil) + '-' + (Get-DilHash $d)) }
    New-Item -ItemType Directory -Force -Path $gen | Out-Null
    Clear-DilControlsCopy -Gen $gen -Controls $ctlGen
    & $dilc (Join-Path $here $pDil) -o $gen --controls $ctlRoot --style $Style @extra
    if ($LASTEXITCODE -ne 0) { throw "dilc failed on $pDil" }
    $ownSets += @{ Srcs = @((Join-Path $here $pCpp)) + @(Get-ChildItem $gen -Filter '*.cpp' | ForEach-Object { $_.FullName })
                   Incs = @($root, $gen, $ctlGen) }
}

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask',
             'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log',
             # localeCompare() and normalize(): a probe that called one did not link
             'dil_builtins_collate', 'dil_collate', 'dil_collate_root', 'dil_normalize', 'dil_locale_case',
             'dil_unicode', 'dil_regex', 'dil_i18n',
             'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems',
             'dil_timer', 'dil_after', 'dil_model', 'dil_loader', 'dil_created', 'dil_signal', 'dil_view',
             'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_reflect',
             'dil_checkgroup', 'dil_popup', 'dil_swipe', 'dil_nav', 'dil_tip', 'dil_glow', 'dil_rect_shadow', 'dil_material',
             'dil_toast', 'dil_date', 'dil_image', 'dil_gif', 'dil_png', 'dil_png_write', 'dil_jpeg_write', 'dil_deflate', 'dil_jpeg', 'dil_inflate',
             'dil_canvas', 'dil_painted', 'dil_gradient_item', 'dil_grab', 'dil_navigator',
             'dil_rich', 'dil_rich_parse', 'dil_markdown', 'dil_rich_md') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
# The dynamic-colour engine and the material-color-utilities it sits on: the
# materialyou theme links them (-Style materialyou).
if ($Style -eq 'materialyou') {
    $render += Get-ChildItem (Join-Path $root 'dil\color') -Filter '*.cpp' | ForEach-Object { $_.FullName }
    $render += Get-ChildItem (Join-Path $root 'dil\third_party\mcu') -Recurse -Filter '*.cc' | ForEach-Object { $_.FullName }
}
$support = @((Join-Path $root 'dil\support\dil_desktop.cpp'), (Join-Path $root 'dil\support\dil_desktop_win32.cpp'),
             (Join-Path $root 'dil\support\dil_drop_win32.cpp'))
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find', 'dil_test_grab') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

# An accessibility build's desktop window answers Narrator through UIA.
$libs = @('opengl32.lib', 'user32.lib', 'gdi32.lib', 'ole32.lib', 'shell32.lib')
if ($Accessibility) {
    $support += Join-Path $root 'dil\support\dil_win32_uia.cpp'
    $libs    += @('oleaut32.lib', 'uiautomationcore.lib')
}
$flags = @('/std:c++17', '/EHsc', '/W4', '/O2', '/D_CRT_SECURE_NO_WARNINGS', '/DDIL_TEST_HOOKS', '/DNOMINMAX')   # NOMINMAX: dil_test_grab.cpp and <windows.h>
if ($Accessibility) { $flags += '/DDIL_ACCESSIBILITY=1' }
if ($D3D11) {
    # dil/CMakeLists.txt's _dil_d3d11_shaders: one header per entry point of dil_d3d11.hlsl.
    $hdrs = Join-Path $root 'build\dt-objs\d3d11-shaders'
    New-Item -ItemType Directory -Force -Path $hdrs | Out-Null
    $hlsl = Join-Path $root 'dil\render\dil_d3d11.hlsl'
    foreach ($e in @('vs_main:vs_4_0:kVsMain', 'ps_main:ps_4_0:kPsMain', 'ps_blur:ps_4_0:kPsBlur', 'ps_shadow:ps_4_0:kPsShadow',
                     'ps_gradient:ps_4_0:kPsGradient', 'ps_roundclip:ps_4_0:kPsRoundClip', 'ps_blendshader:ps_4_0:kPsBlendShader',
                     'ps_colormatrix:ps_4_0:kPsColorMatrix', 'ps_opacitymask:ps_4_0:kPsOpacityMask',
                     'ps_innershadow:ps_4_0:kPsInnerShadow', 'ps_pattern:ps_4_0:kPsPattern',
                     'ps_boxshadow:ps_4_0:kPsBoxShadow', 'ps_sdftext:ps_4_0:kPsSdfText',
                     'ps_lcdtext:ps_4_0:kPsLcdText')) {
        $entry, $profile, $var = $e -split ':'
        $h = Join-Path $hdrs "$var.h"
        if ((Test-Path $h) -and (Get-Item $h).LastWriteTimeUtc -ge (Get-Item $hlsl).LastWriteTimeUtc) { continue }
        & $fxc.FullName /nologo /T $profile /E $entry /O3 /Vn $var /Fh $h $hlsl | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "fxc failed on $entry" }
    }
    $flags   += @('/DDIL_GPU_DISPATCH', '/DDIL_HAVE_D3D11', "/I$hdrs")
    $support += Join-Path $root 'dil\support\dil_win32_surface.cpp'
    $libs    += @('d3d11.lib', 'dxgi.lib', 'dcomp.lib')
}

$out = Invoke-DilBuild -Exe $exe -Work $work -Flags $flags -Includes @($root, $ctlGen) `
    -Shared (@($ctlCpp) + $runtime + $render + $support + $dtest) -Own $ownSets -LinkOptions (@('/INCREMENTAL:NO') + $libs)
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}

Invoke-DilTestExe $exe $TestArgs
exit $LASTEXITCODE
