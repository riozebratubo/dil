<#
.SYNOPSIS
    The plain C++ runtime suites over models and views -- runtime-models-views'
    six *-runtime-dtest.ps1, and net-req's scroll-runtime-dtest.ps1 -- linked
    into one exe and run in one process: what tests\dil-test.ps1 runs in place
    of their own scripts (2026-10-30).

.DESCRIPTION
    No .dil and no dilc: each suite drives the runtime's classes against a
    delegate or model it writes by hand, and all seven built the same runtime
    with the same flags around their one .cpp. scroll-runtime is net-req's (its
    script stays there) and built at /W3; here it is /W4 like the rest. Each
    suite's own script still builds it alone. -TestArgs reaches the exe:
    'ViewRuntime/*' runs one suite, '-shuffle' mixes their order.

.EXAMPLE
    .\tests\runtime-models-views\models-runtime-bundle.ps1
    .\tests\runtime-models-views\models-runtime-bundle.ps1 -TestArgs 'Scroll/*'
#>
[CmdletBinding()]
param([switch] $Quiet, [string[]] $TestArgs = @())

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilBundle

# Each line one suite (DIL_TEST's first name), what a -TestArgs filter names.
$suites = @(
    # PathViewRuntime -- dil::PathView placing a hand-written delegate along its path.
    'pathview_runtime_dtest.cpp',
    # QueueRuntime -- dil::ModelQueue merging changes and replaying them.
    'queue_runtime_dtest.cpp',
    # SortFilterRuntime -- dil::SortFilter and dil::GroupModel over a VecModel,
    # every notice a listener sees.
    'sortfilter_runtime_dtest.cpp',
    # TableRuntime -- dil::TableView against a hand-written delegate.
    'table_runtime_dtest.cpp',
    # TreeRuntime -- dil::TreeRows over a TreeModel and a ListTree of recursive structs.
    'tree_runtime_dtest.cpp',
    # ViewRuntime -- dil::ListView and dil::GridView against a hand-written delegate.
    'view_runtime_dtest.cpp',
    # Scroll (from net-req) -- the Android scroll physics: fling curve, velocity
    # tracker, coasting, limits and gesture arbitration.
    '..\net-req\scroll_runtime_dtest.cpp'
)

# The runtime each of the seven scripts linked (tree-runtime-dtest.ps1's list).
# dil_test.cpp and dil_test_main.cpp only: no dil_test_loop.cpp/dil_after.cpp,
# whose pump() wants run_posted/run_due_timers that nothing here calls.
$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

Invoke-DilBundle -Name 'models-runtime-dtest' -Dir $PSScriptRoot -Suites $suites `
    -Shared ($runtime + $render + $support + $dtest) -Libs @('opengl32.lib', 'user32.lib') `
    -Flags @('/std:c++17', '/EHsc', '/W4', '/O2', '/D_CRT_SECURE_NO_WARNINGS') -TestArgs $TestArgs -Quiet:$Quiet
exit $LASTEXITCODE
