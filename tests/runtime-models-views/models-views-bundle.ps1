<#
.SYNOPSIS
    runtime-models-views' nine screen suites, and runtime-platform's platform and
    paint-cache, linked into one exe and run in one process: what
    tests\dil-test.ps1 runs in place of their own scripts (2026-10-30).

.DESCRIPTION
    blocks, chooser, created, models, pathview, placement, tree and views-dtest.ps1 each
    built the same runtime with the same flags (DIL_TEST_HOOKS, no controls)
    around one screen of their own; here each screen's .dil compiles into a gen
    dir of its own and they link once (tests\harness\dil-cl.ps1's
    Invoke-DilBundle). Each suite's own script still builds it alone.

    Joined later the same day, from scripts that built one file or flag apart:
    stage5 and table (no dil_reflect and no DIL_TEST_HOOKS; built with both
    here, like the other screens), and runtime-platform's platform and
    paint-cache (dil_date, which the runtime below now has for all of them).
    stage5-test.dil's Person became SortPerson: table's and views' Person has
    a team, and one exe keeps one layout for a name (Invoke-DilBundle refuses
    two). platform writes its settings file where it runs --
    build\models-views-dtest, as Invoke-DilBundle runs the exe there;
    paint-cache reads its counters as differences, so what ran before it does
    not matter. -TestArgs reaches the exe: 'Tree/*' runs one
    suite, '-shuffle' mixes their order.

.EXAMPLE
    .\tests\runtime-models-views\models-views-bundle.ps1
    .\tests\runtime-models-views\models-views-bundle.ps1 -TestArgs 'Models/*'
#>
[CmdletBinding()]
param([switch] $Quiet, [string[]] $TestArgs = @())

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilBundle

# 'screen.dil|suite.cpp': each line one suite (DIL_TEST's first name), what a
# -TestArgs filter names.
$suites = @(
    # Blocks, GlobalInCopies -- blocks inside blocks, and if/else: a copy per
    # group with its handlers, globals read from inside the copies.
    'blocks-test.dil|blocks_dtest.cpp',
    # Chooser -- DelegateChooser by a row's `kind`, and ObjectModel.
    'chooser-test.dil|chooser_dtest.cpp',
    # Created -- instances created and destroyed while running: their count,
    # children and what their statements report.
    'created-test.dil|created_dtest.cpp',
    # Models -- models of every kind, changed from C++ and from DIL statements,
    # as one long flow of state.
    'models-test.dil|models_dtest.cpp',
    # PathView -- a carousel over a list property: the current row in the
    # middle, scaled; taps and flicks.
    'pathview-test.dil|pathview_dtest.cpp',
    # Tree -- a TreeView over a recursive struct list: columns, expanding a node.
    'tree-test.dil|tree_dtest.cpp',
    # Views -- ListViews over a model<Person>, an int, a list: delegates, taps,
    # what the handlers report.
    'views-test.dil|views_dtest.cpp',
    # Stage5 -- a Repeater over a SortFilterModel of a list property, sorted
    # and filtered; DelegateModel; what the handlers report.
    'stage5-test.dil|stage5_dtest.cpp',
    # Table -- a TableView with its HorizontalHeaderView: titles from the
    # columns, a tap on one sorts by it.
    'table-test.dil|table_dtest.cpp',
    # Placement -- what a frame is spared placing (a binding that comes out
    # the same marks nothing, copies touched up in place, Dil.callLater's
    # holder recomputed only when work ran), and that it still comes out right.
    # --accessibility: its copies' Accessible.name, worked out only while read.
    'placement-test.dil|placement_dtest.cpp|--accessibility',

    # From runtime-platform:
    # Platform -- Screen.* following the host, the sp unit following the font
    # scale, `persist property` surviving a restart (a settings file in the
    # dir it runs in), onActivated/onSuspended, the back key's last stop, the
    # clipboard: one continuous test.
    '..\runtime-platform\platform-test.dil|..\runtime-platform\platform_dtest.cpp',
    # PaintCache -- a static subtree is recorded once and replayed, and the
    # replay puts in the draw list exactly what painting would, however the
    # card is moved, clipped, faded or resized.
    '..\runtime-platform\paint-cache-test.dil|..\runtime-platform\paint_cache_dtest.cpp'
)

# The runtime blocks-dtest.ps1 linked, and dil_date (platform and paint-cache's
# scripts had it).
$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_after', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_reflect', 'dil_date') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

Invoke-DilBundle -Name 'models-views-dtest' -Dir $PSScriptRoot -Suites $suites `
    -Shared ($runtime + $render + $support + $dtest) -Libs @('opengl32.lib', 'user32.lib') `
    -Flags @('/std:c++17', '/EHsc', '/W4', '/O2', '/D_CRT_SECURE_NO_WARNINGS', '/DDIL_TEST_HOOKS') -TestArgs $TestArgs -Quiet:$Quiet
exit $LASTEXITCODE
