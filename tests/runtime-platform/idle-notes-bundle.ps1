<#
.SYNOPSIS
    runtime-platform's idle and notes-sample suites linked into one exe and run
    in one process: what tests\dil-test.ps1 runs in place of their own scripts
    (2026-10-30).

.DESCRIPTION
    Both drive their screen with raw begin_region()/build()/end() frames and a
    clock of their own -- a host that sometimes skips a frame, which
    dil::test::Screen<T> cannot be -- with the material controls, the same
    runtime and no DIL_TEST_HOOKS. idle-dtest.ps1 defined DIL_STYLE_MATERIAL
    and notes-sample-dtest.ps1 did not; nothing in either reads it, so here
    both have it. Each suite's own script still builds it alone. Notes clears
    dil::settings where its tests begin. -TestArgs reaches the exe: 'Idle/*'
    runs one suite, '-shuffle' mixes their order.

.EXAMPLE
    .\tests\runtime-platform\idle-notes-bundle.ps1
    .\tests\runtime-platform\idle-notes-bundle.ps1 -TestArgs 'Notes/*'
#>
[CmdletBinding()]
param([switch] $Quiet, [string[]] $TestArgs = @())

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilBundle

# Each line one suite (DIL_TEST's first name), what a -TestArgs filter names.
$suites = @(
    # Idle -- a settled screen asks for no frames: what a hidden StackLayout
    # page holds (a list, a running animation) keeps nothing awake.
    'idle-test.dil|idle_dtest.cpp',
    # Notes -- samples\notes as the phone runs it, nothing added: first run,
    # search and tabs, a widened screen and a 2.75 px/dp density, a restart.
    '..\..\samples\notes\note_row.dil,..\..\samples\notes\notes.dil|notes_sample_dtest.cpp'
)

# The runtime both scripts linked.
$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_after', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip', 'dil_swipe', 'dil_nav',
             'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

Invoke-DilBundle -Name 'idle-notes-dtest' -Dir $PSScriptRoot -Suites $suites -Controls -Style material `
    -Shared ($runtime + $render + $support + $dtest) -Libs @('opengl32.lib', 'user32.lib') `
    -Flags @('/std:c++17', '/EHsc', '/W4', '/O2', '/D_CRT_SECURE_NO_WARNINGS', '/DDIL_STYLE_MATERIAL') -TestArgs $TestArgs -Quiet:$Quiet
exit $LASTEXITCODE
