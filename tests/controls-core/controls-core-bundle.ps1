<#
.SYNOPSIS
    Eleven of controls-core's dil::test suites linked into one exe and run in
    one process: what tests\dil-test.ps1 runs in place of their own scripts
    (2026-10-30).

.DESCRIPTION
    basic, calendar, controls, delay-link, flow, keyboard, nav, overlay,
    signals, stack and text-dtest.ps1 each built the same runtime with the same
    flags around one screen; here every screen's .dil compiles into a gen dir
    of its own, every suite's .cpp is compiled against that dir only, and they
    link once. Each suite's own script still builds it alone (and under
    another -Style), for running one by hand. icon-dtest.ps1 is not here: it
    links a different runtime (dil_vicon's sheets) and its own icon catalogue.

    The suites share the process: Calendar sets the i18n language and puts
    "en" back at its end; the others change nothing outside their screens. A
    crash runs the tests after it again (Invoke-DilTestExe). -TestArgs reaches
    the exe: 'Nav/*' runs one suite, '-shuffle' mixes their order.

.EXAMPLE
    .\tests\controls-core\controls-core-bundle.ps1
    .\tests\controls-core\controls-core-bundle.ps1 -TestArgs 'Overlay/*'
    .\tests\controls-core\controls-core-bundle.ps1 -Style simple
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $Style = 'material', [string[]] $TestArgs = @())

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilBundle

# 'screen.dil|suite.cpp': each line one suite (DIL_TEST's first name), what a
# -TestArgs filter names.
$suites = @(
    # Basic -- the basic controls: CheckBox, RadioButton, Switch, Slider,
    # RangeSlider, Dial, SpinBox, ProgressBar...: checking, values, shown.
    'basic-test.dil|basic_dtest.cpp',
    # Calendar -- MonthGrid and DayOfWeekRow cell by cell against the reference's, in
    # English, German and Portuguese (sets the language; "en" again at its end).
    'calendar-test.dil|calendar_dtest.cpp',
    # Controls -- Button under the style: taps through a ScrollView, checkable,
    # disabled, its own background, colour and label, and the Theme.
    'controls-test.dil|controls_dtest.cpp',
    # DelayLink -- a DelayButton or DelayToolButton given a progressBar fills it
    # instead of drawing its own progress; sized as a ToolButton beside it.
    'delay-link-test.dil|delay_link_dtest.cpp',
    # Flow -- a Flow of buttons wraps inside a ScrollView (the gallery's last row).
    'flow-probe.dil|flow_dtest.cpp',
    # Keyboard -- the soft keyboard coming up: the focused field scrolls above it,
    # a pinned footer field rides on it (raw frames: the region changes size).
    'keyboard-test.dil|keyboard_dtest.cpp',
    # Nav -- ToolBar, TabBar, StackView pages, SwipeView with PageIndicator,
    # SplitView: taps, drags and keys.
    'nav-test.dil|nav_dtest.cpp',
    # Overlay -- Popup, Dialog, Drawer, Menu and ToolTip over the screen (raw
    # frames: it calls functions on nested elements).
    'overlay-test.dil|overlay_dtest.cpp',
    # Signals -- a list's movement and flick signals, a pinch through
    # on<Prop>Changed, a dialog's about-to-show/hide.
    'signals-test.dil|signals_dtest.cpp',
    # Stack -- a StackLayout under a header takes what is left; a page taller
    # than the screen and a ScrollView page.
    'stack-probe.dil|stack_dtest.cpp',
    # Text -- TextField, password, TextArea, ComboBox, Tumbler and the list
    # delegates (ItemDelegate, CheckDelegate, SwipeDelegate).
    'text-test.dil|text_dtest.cpp'
)

# The runtime every one of the eleven scripts linked (basic-dtest.ps1's list),
# with overlay-dtest.ps1's additions for the styles that need them.
$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_vicon', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip', 'dil_swipe', 'dil_nav',
             'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif', 'dil_reflect', 'dil_after') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
if ($Style -in 'material2', 'materialp') {
    # ElevationShadow is a RectangularShadow (dil_rect_shadow) since the old
    # shadow went (2026-12): the bundle failed to link under both.
    $runtime += @('dil_glow', 'dil_material', 'dil_rect_shadow') | ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
} elseif ($Style -eq 'neu') {
    # Its raised and sunk parts are RectangularShadows: the bundle did not link
    # without it (and said nothing of why, the error lines being lost -- dil-cl.ps1).
    $runtime += Join-Path $root 'dil\runtime\dil_rect_shadow.cpp'
} elseif ($Style -in 'fluent', 'cupertino', 'materialyou') {
    # Their PopupBackground throws its shadow with a RectangularGlow.
    $runtime += Join-Path $root 'dil\runtime\dil_glow.cpp'
}
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
# The dynamic-colour engine and the material-color-utilities it sits on: the
# materialyou theme links them.
if ($Style -eq 'materialyou') {
    $render += Get-ChildItem (Join-Path $root 'dil\color') -Filter '*.cpp' | ForEach-Object { $_.FullName }
    $render += Get-ChildItem (Join-Path $root 'dil\third_party\mcu') -Recurse -Filter '*.cc' | ForEach-Object { $_.FullName }
}
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$flags = @('/std:c++17', '/EHsc', '/W4', '/O2', '/D_CRT_SECURE_NO_WARNINGS', '/DDIL_TEST_HOOKS', "/DDIL_STYLE_$($Style.ToUpper())")
Invoke-DilBundle -Name "controls-core-dtest-$Style" -Dir $PSScriptRoot -Suites $suites -Controls -Style $Style `
    -Shared ($runtime + $render + $support + $dtest) -Flags $flags -Libs @('opengl32.lib', 'user32.lib') -TestArgs $TestArgs -Quiet:$Quiet
exit $LASTEXITCODE
