<#
.SYNOPSIS
    Every material-style dil::test probe that tests\regress\dtest-run.ps1 builds,
    linked into one exe and run in one process: what tests\dil-test.ps1 runs in
    place of their own *-dtest.ps1 scripts (2026-10-30).

.DESCRIPTION
    One exe instead of seventeen: the runtime and controls are compiled once
    (and kept, tests\harness\dil-cl.ps1), there is one link, and one process
    starts one GL context. Each probe keeps its own script, which builds it
    alone, for running one of them by hand.

    The probes share the process, so one that changes what the whole process
    draws text with puts it back when its suite ends (tests\regress\dtest_bundle.h);
    every Screen already starts from an empty glyph atlas. A probe that crashes
    has the tests after it run again (Invoke-DilTestExe). -TestArgs reaches the
    exe: 'ZeroSize/*' runs one probe's suite, '-shuffle' mixes their order.

.EXAMPLE
    .\tests\regress\probes-material-bundle.ps1
    .\tests\regress\probes-material-bundle.ps1 -TestArgs 'Render/*'
    .\tests\regress\probes-material-bundle.ps1 -TestArgs '-shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [string[]] $TestArgs = @())   # -Quiet: tests\dil-test.ps1 passes it

$ErrorActionPreference = 'Stop'

# 'dir|dil|cpp', dir relative to tests\regress. Each line's suite (DIL_TEST's
# first name) is what a -TestArgs filter names.
$probes = @(
    # ZeroSize -- Row, Column, Grid and Flow leave out a child with no width or
    # no height, as the positioners do (2026-10-24).
    '..\runtime-layout|zero-size-probe.dil|zero_size_probe_dtest.cpp',
    # InstanceMeasure -- a binding reading what a component instance measures
    # to hears it change after its first measure: a Flickable as tall as a
    # form of late-settling rows (an app's field dialog, 2026-11-01).
    '..\runtime-layout|instance-measure-probe.dil|instance_measure_probe_dtest.cpp',
    # ColumnMirror -- a mirrored Column leaves a child with no anchors at its
    # own x, as the Column does; only anchored ones turn over (2026-11-05f).
    '..\runtime-layout|column-mirror-probe.dil|column_mirror_probe_dtest.cpp',
    # DialAngles -- Dial's startAngle/endAngle (the reference's -140..140 by default) and
    # the circular pointing, against the recorded run numbers (2026-11-05f).
    '..\controls-pick|dial-angles-probe.dil|dial_angles_probe_dtest.cpp',
    # ColorPicker, ColorPickerPalette -- the inline picker, the swatch presets, taps,
    # arrow keys, the custom swatch, and the ColorDialog built on the picker (2026-11-18).
    '..\controls-pick|color-picker-probe.dil|color_picker_probe_dtest.cpp',
    # StretchFactor -- Layout.horizontalStretchFactor/verticalStretchFactor share
    # room as the layouts do, in rows, columns and grids (2026-11-05f).
    '..\runtime-layout|stretch-factor-probe.dil|stretch_factor_probe_dtest.cpp',
    # NotANumber -- a NaN, an infinity or INT_MAX written to a place, a margin,
    # a path point, a scale or a column count for a frame: nothing thrown, no
    # hang, and the screen right once the value is sane again (2026-11-14).
    '..\runtime-layout|not-a-number-probe.dil|not_a_number_probe_dtest.cpp',
    # ScaleChange -- the display's scale changing while a screen is up (a window
    # on a monitor of another DPI): lengths handlers wrote, scroll positions, a
    # table's columns and a SplitView's panes follow it; and a handler's write
    # replaces the binding an instance's own component gave (2026-11-14).
    '..\runtime-layout|scale-change-probe.dil|scale_change_probe_dtest.cpp',
    # StackPage -- a StackLayout's page shown for the first time is laid out in
    # the frame its index names it, with nothing else on the screen changing:
    # by a binding, by a handler, from an index that named no page (2026-11-14d).
    '..\runtime-layout|stack-page-probe.dil|stack_page_probe_dtest.cpp',
    # FlowColumns -- a TopToBottom Flow's implicitWidth is the columns it draws at
    # its height, in a Row, a RowLayout and a binding (2026-11-21d).
    '..\runtime-layout|flow-columns-probe.dil|flow_columns_probe_dtest.cpp',
    # ListRtl -- ListView/GridView right to left (layoutDirection, LayoutMirroring):
    # the placement, contentX/originX/indexAt, drag direction, keys (2026-11-05f).
    '..\runtime-models-views|list-rtl-probe.dil|list_rtl_probe_dtest.cpp',
    # MakeLocale -- Dil.locale(name), its properties and names, toLocaleString(locale,
    # format, precision), Number.fromLocaleString in DIL code (2026-11-05f).
    '..\lang-logic-types|locale-names-probe.dil|locale_names_dtest.cpp',

    # JsNumbers -- toFixed() ties, a real's JavaScript spelling, Dil.tint()'s
    # alpha, parseInt/parseFloat (2026-10-24).
    '..\lang-logic-types|js-numbers-probe.dil|js_numbers_probe_dtest.cpp',
    # JsStrings -- string and list methods against the reference run's answers:
    # negative and crossed indices, split limits, first-match replace, pads,
    # case past ASCII, regex split/replace/search (2026-11-05f).
    '..\lang-logic-types|js-strings-probe.dil|js_strings_probe_dtest.cpp',
    # JsMath -- arithmetic and Math.* against the reference run's answers: int / int
    # a real, truncation into an int, % of a negative, round's half up, shifts
    # and bitwise ops, and DIL's int wrap past INT_MAX (2026-11-05f).
    '..\lang-logic-types|js-math-probe.dil|js_math_probe_dtest.cpp',
    # Dilc1028, Dilc1028b, Dilc1029 -- what each dilc review fixed, as the
    # generated code runs it (2026-10-28, its second pass, 2026-10-29).
    '..\lang-logic-types|dilc-1028-probe.dil|dilc_1028_probe_dtest.cpp',
    '..\lang-logic-types|dilc-1028b-probe.dil|dilc_1028b_probe_dtest.cpp',
    '..\lang-logic-types|dilc-1029-probe.dil|dilc_1029_probe_dtest.cpp',
    # Dilc1101 -- the review of 2026-11-01: inherited handler parameters,
    # \u{...} in templates, Clipboard.* to a global and a hidden page (it hooks
    # the clipboard and puts it back), if chains.
    '..\lang-logic-types|dilc-1101-probe.dil|dilc_1101_probe_dtest.cpp',
    # Dilc1111 -- the review of 2026-11-11: a size read off a Column of `for`
    # rows, what reads such a property when a block makes copies, removeAt's
    # index before the walk to its list.
    '..\lang-logic-types|dilc-1111-probe.dil|dilc_1111_probe_dtest.cpp',
    # Chk1111 -- the checkables against the reference controls, 2026-11-11: a
    # ButtonGroup's checkState written, a RadioButton outside any set, a
    # tristate CheckBox in an exclusive group.
    '..\controls-core|checkables-1111-probe.dil|checkables_1111_probe_dtest.cpp',
    # Nav1111 -- ComboBox and Menu against the reference controls, 2026-11-11: Space
    # on an open list, a key landing on the current row, open() on what is up,
    # an editable ComboBox reached by Tab and a row taken from its list.
    '..\controls-core|navctl-1111-probe.dil|navctl_1111_probe_dtest.cpp',
    '..\controls-core|combo-bar-1118-probe.dil|combo_bar_1118_probe_dtest.cpp',
    # Ctl1112 -- buttons, SpinBox, Drawer and Tumbler against the reference controls,
    # 2026-11-12: a press let go off a button is canceled, a button disabled
    # under the finger lets go, a SpinBox's field takes its range's digits, a
    # Drawer that is not interactive stays, a Tumbler keeps its row.
    '..\controls-core|ctl-1112-probe.dil|ctl_1112_probe_dtest.cpp',
    # Ctl1115Buttons -- the fourteen button-like controls through the same
    # gestures, 2026-11-15: a tap, a click, a press taken away, Space and
    # click() say the same on all of them; a finger's press holds while a
    # mouse rests elsewhere; a MenuItem says clicked; a wrapped Button keeps
    # its font weight.
    '..\controls-core|buttons-1115-probe.dil|buttons_1115_probe_dtest.cpp',
    # Ctl1115Common -- the members the controls share, 2026-11-15: `padding`
    # written is every side on every control and left alone is the style's;
    # the font group reaches a button's label; the wheel steps a control that
    # asks for it (wheelEnabled) and no other.
    '..\controls-core|common-1115-probe.dil|common_1115_probe_dtest.cpp',
    # Ctl1115Touch -- the second controls review of 2026-11-15: a second
    # finger on a held button or a dragged slider goes nowhere (it pressed
    # what lay behind) while a pinch under the area still gets it; Space and
    # the pointer on one button are one click; a SwipeDelegate given a height
    # fills it; a wide SpinBox keeps its - and + at its ends.
    '..\controls-core|touch-1115-probe.dil|touch_1115_probe_dtest.cpp',
    # Ctl1115Wheel -- the third controls review of 2026-11-15: a touchpad's
    # parts of a notch are gathered into steps (each used to be one) on
    # SpinBox, ComboBox, Tumbler and TabBar; the time picker's spin boxes go
    # round the clock; a CodeView's tab is columns, coloured or not; a
    # MessageDialog with a long detailedText scrolls above its buttons.
    '..\controls-core|wheel-1115-probe.dil|wheel_1115_probe_dtest.cpp',
    # EditableToolBar -- 2026-11-21: the written order
    # as the default, merging a saved one, the divider rule, ⋯ (and a cut
    # piece neither drawn nor hit), edit mode, a Repeater's refill among the
    # pieces, the model variant and its delegate slot.
    '..\controls-core|editable-toolbar-1121-probe.dil|editable_toolbar_1121_probe_dtest.cpp',
    # Ctl1123b -- controls review 2026-11-23b (tests\regress\controls-1123b):
    # DatePicker's time row, years' keys, Today/Now, wheel and swipe;
    # AutocompleteField's arrows under a resting mouse; BottomSheet's drag
    # cap, new detents, late list and no polling; LargeTopAppBar's range; a
    # Text as wide as itself not elided.
    '..\controls-core|review-1123b-probe.dil|review_1123b_probe_dtest.cpp',
    # Ctl1123c -- controls review 2026-11-23c (tests\regress\controls-1123c):
    # PullToRefresh / BottomSheet with their view swapped, AutocompleteField's
    # highlight after typing and under a resting mouse, DatePicker's swipe
    # inside a wide day.
    '..\controls-core|review-1123c-probe.dil|review_1123c_probe_dtest.cpp',
    # Ctl1123d -- controls review 2026-11-23d (tests\regress\controls-1123d):
    # controls destroyed while active (popups up, presses held, drags under
    # way), rows and children going while in use (a Menu's highlighted row, a
    # pressed PageIndicator dot), ranges changing under a press.
    '..\controls-core|review-1123d-probe.dil|review_1123d_probe_dtest.cpp',
    # Ctl1123e -- controls review 2026-11-23e (tests\regress\controls-1123e):
    # a screen's handlers fighting the control that called them (veto, clamp,
    # reformat, re-open, model swapped or emptied, the control taken away in
    # its own signal); editable ComboBox's added row made current; pressed().
    '..\controls-core|review-1123e-probe.dil|review_1123e_probe_dtest.cpp',
    # Ctl1123f -- controls review 2026-11-23f (tests\regress\controls-1123f):
    # controls at a 200% text size (and a change while up), open popups
    # included; a Menu growing past menuWidth to its widest row.
    '..\controls-core|review-1123f-probe.dil|review_1123f_probe_dtest.cpp',
    # Ctl1124Theme / Ctl1124Resize / Ctl1124Edge -- controls review 2026-11-24
    # (tests\regress\controls-1124): a theme or accent changed live (popups up)
    # draws as one built so, a Dialog's scrim follows while it is up; a window
    # resized lays out as one built at that size; popups at every edge stay on.
    '..\controls-core|review-1124-probe.dil|review_1124_probe_dtest.cpp',
    # Ctl1124bSwipe / Ctl1124bDelay / Ctl1124bColours -- controls review
    # 2026-11-24b (tests\regress\controls-1124b): a SwipeDelegate swiped open and
    # closed rests where it began; a checked DelayButton shows no sweep; the
    # colour pairs the contrast audit measured read (run -Style to check others).
    '..\controls-core|review-1124b-probe.dil|review_1124b_probe_dtest.cpp',
    # Ctl1124cStack / Ctl1124cTumbler / Ctl1124cHover / Ctl1124cPopup /
    # Ctl1124cSnap -- controls review 2026-11-24c (tests\regress\controls-1124c):
    # a page written before the top one slides in over it; a spinning Tumbler
    # keeps its middle drawn; a finger press is not hover; a Popup fades in and
    # out; a small rounded box draws the same at any sub-pixel place (125%).
    '..\controls-core|review-1124c-probe.dil|review_1124c_probe_dtest.cpp',
    # Ctl1124dStates / Ctl1124dBaseline / Ctl1124dFocus / Ctl1124dPress /
    # Ctl1124dHeight / Ctl1124dHandles -- controls review 2026-11-24d
    # (tests\regress\controls-1124d): a held ComboBox, a hovered or held Dial and
    # a hovered SwipeDelegate show it; TextField, ComboBox and TextArea share
    # their text rows; keyboard focus shows on indicators and delegates and no
    # ring crosses a CheckBox's label; a dark flat press shows; an empty Button
    # is as tall as one with text; touch handles and bar take the field's colours.
    '..\controls-core|review-1124d-probe.dil|review_1124d_probe_dtest.cpp',
    # Ctl1125Swipe / Ctl1125Page / Ctl1125Rtl / Ctl1125Dialog -- controls review
    # 2026-11-25 (tests\regress\controls-1125): a Slider, RangeSlider, Switch,
    # Dial or SwipeDelegate keeps its drag on a SwipeView's page, and a vertical
    # Slider or Dial in a page that scrolls; the wheel passes a sideways
    # SwipeView to the page; a mouse below a TextArea's text selects; right to
    # left a TimePicker keeps the hour first, an editable ComboBox's text starts
    # at the right and a dialog's Right goes right; a ComboBox list back at its
    # first row shows its top padding.
    '..\controls-core|review-1125-probe.dil|review_1125_probe_dtest.cpp',
    # Fix1225 -- controls review 2026-12-25 (tests\regress\controls-1225): the
    # arrows walk tabs and navigation items; step marks are counted whole; a
    # modal BottomSheet has the keyboard; a ComboBox's key search takes a word;
    # a Tumbler's Home and End; a Dialog's buttons stack when too wide; a menu
    # gives the keyboard back; a picker's strip waits for the release; a
    # SegmentedButton's choice follows fewer options; many tabs scroll.
    'controls-1225|fix-probe.dil|fix_probe_dtest.cpp',
    # Fix1225b -- the same day's second pass (tests\regress\controls-1225b):
    # scrolling tabs as wide as their labels, Home and End on a TabBar; bars
    # in a window's body add no inset; a Dial that is not live says moved; a
    # SpinBox keeps its width; Page keys in an open ComboBox; a menu row's
    # shortcut; a sheet follows its list past a TabBar; lines that do not
    # wrap scroll sideways; a held Space let go with the focus; the wheel on
    # a RangeSlider; a colour dialog with no buttons keeps its pick.
    'controls-1225b|fix-probe.dil|fix_probe_dtest.cpp',
    # Fix1225c -- the same day's third pass (tests\regress\controls-1225c): a
    # repeating Enter answers no dialog; Space inside a word typed on a
    # ComboBox; Page, Home and End on a SpinBox; the keys on a Dial that
    # wraps; a mouse's click turns a Dial; suggestions ranked and without
    # accents; a typed date read kindly; a year goes on to its months; a
    # TimePickerDialog; a long tip's time; a menu's radio rows.
    'controls-1225c|fix-probe.dil|fix_probe_dtest.cpp',
    # Fix1225d -- the same day's fourth pass (tests\regress\controls-1225d):
    # Enter clicks the focused button of a dialog's content; Escape shuts a
    # field's suggestions before its dialog, is a pushed page's own before it
    # pops, and is counted by a dialog that keeps it; an empty ComboBox opens
    # nothing; a BottomSheet says opened once it is up; the months' keys.
    'controls-1225d|fix-probe.dil|fix_probe_dtest.cpp',
    # Fix1231b -- the controls audit of 2026-12-31 (tests\regress\controls-1231b):
    # Return on a SwipeDelegate, + and - on a TimePicker's boxes, steps from off
    # the grid, the wheel on a wrapping Dial, a clicked SpinBox's ring, a
    # TextArea's padding, a ComboBox's floating label.
    'controls-1231b|fix-probe.dil|fix_probe_dtest.cpp',
    # Fix0101e -- the eighth controls audit, 2027-01-01 (tests\regress\controls-0101e):
    # a BottomSheet's first opening slides, whole-dp heights of CheckBox,
    # RadioButton and ToolButton, what moves by itself at rest out of sight, a
    # focused read-only field at rest, a tint and an outline written alone, a
    # finger going up from a Dial's middle scrolling the page.
    'controls-0101e|fix-0101e-probe.dil|fix_0101e_probe_dtest.cpp',
    # Fix0101f -- the ninth controls audit, 2027-01-01 (tests\regress\controls-0101f):
    # Material.accent on a container or a control, containers solid to a
    # press, children in a CheckDelegate and a SwipeDelegate, Space held as a
    # hold, ComboBox.step(), a navigation item tapped again, a picker built late.
    'controls-0101f|fix-0101f-probe.dil|fix_0101f_probe_dtest.cpp',
    # Mirror1112 -- controls under LayoutMirroring and in a right-to-left
    # language against the reference controls, 2026-11-12: a control is mirrored when
    # its layout is, and a popup's layout takes the language's direction.
    '..\controls-core|mirror-1112-probe.dil|mirror_1112_probe_dtest.cpp',
    # KeyNav1111 -- keys against the reference Quick, 2026-11-11: Keys, then the element,
    # then KeyNavigation (a text field's cursor before focus moves on), the way
    # back a KeyNavigation link implies, Keys.forwardTo before the handlers.
    '..\runtime-input|keynav-1111-probe.dil|keynav_1111_probe_dtest.cpp',
    # Pointer1111 -- the pointer against the reference Quick, 2026-11-11: a click not kept
    # going on down (propagateComposedEvents), a hovering area keeping the
    # hover from what it covers, a mouse with a button held, a TapHandler
    # inside a MouseArea.
    '..\runtime-input|pointer-1111-probe.dil|pointer_1111_probe_dtest.cpp',
    # XformDrag1111 -- dragging inside something scaled or turned, 2026-11-11:
    # a DragHandler's, a MouseArea's and a PinchHandler's target, a Flickable.
    '..\runtime-input|xform-drag-1111-probe.dil|xform_drag_1111_probe_dtest.cpp',
    # Flick1111 -- a Flickable and what is inside it against the reference Quick,
    # 2026-11-11: a MouseArea dragging its target keeps the gesture, a plain
    # wheel over a sideways row is the page's.
    '..\runtime-input|flick-1111-probe.dil|flick_1111_probe_dtest.cpp',
    # TextMouse1112 -- a mouse on a TextInput and a TextEdit, 2026-11-12:
    # Shift+click, a drag from its first pixel, a third click, a drag by words
    # after a double click, and the buttons that are not the left one.
    '..\runtime-input|text-mouse-1112-probe.dil|text_mouse_1112_probe_dtest.cpp',
    # Cursor1229 -- the pointer's shape over text, 2026-12-29: the I-beam over a
    # field, the hand over a link that answers, an area's own shape above them.
    '..\runtime-input|cursor-1229-probe.dil|cursor_1229_probe_dtest.cpp',
    # ListNav1111 -- a ListView's current row against the reference Quick, 2026-11-11:
    # the last row under StrictlyEnforceRange, header and footer shown with
    # the first and last row, stepping back from no row.
    '..\runtime-models-views|listnav-1111-probe.dil|listnav_1111_probe_dtest.cpp',
    # PathView1112 -- a PathView against the reference Quick, 2026-11-12c: ApplyRange and
    # a path with fewer rows than there are bring the current row back,
    # SnapPosition is the range's start, Contain with every row on the path.
    '..\runtime-models-views|pathview-1112-probe.dil|pathview_1112_probe_dtest.cpp',

    # Framework1102f -- the core runtime review of 2026-11-02f: a handler that
    # creates into the list or container being walked, MouseArea's release
    # after a drag, a drag whose item goes, a reparent into itself, anchors to
    # hidden siblings, a hidden Loader, negative z, centred anchors rounded,
    # Timer interval/start/restart.
    'framework-1102f|framework-1102f.dil|framework_1102f_dtest.cpp',
    # Framework1102g -- the review of 2026-11-02g: focus settled while a hidden
    # field's handler gives it up, TextField focus/Tab/Keys through its editor,
    # a polled binding's first frame, currentIndexCleared, no tap after a long
    # press, a TableView's current row removed, TreeChildren's root.
    'framework-1102g|framework-1102g.dil|framework_1102g_dtest.cpp',
    # RichLag, WheelDp, DropDp -- the review of 2026-11-03c: a RichText's or
    # MarkdownText's size in the frame its text changes (it lagged a change
    # behind), `&nbsp;` unbreakable, wheel and drop positions in dp.
    'framework-1103c|framework-1103c.dil|framework_1103c_dtest.cpp',
    # GridFlow -- the whole-DIL review of 2026-11-04: GridLayout places its
    # children in order as the reference does (a positioned child moves the flow, a
    # rowSpan needs every row it covers free); EscapeJs -- string literals'
    # escapes as JavaScript's (\% is %, \b \f \v, a CRLF line continuation).
    'framework-1104|framework-1104.dil|framework_1104_dtest.cpp',
    # R1106Adopt, R1106Bar, R1106Canvas -- the whole-DIL review of 2026-11-06:
    # a created instance moved to another owner's list wakes that owner (its
    # Wake was left on the first, freed with it), a right-to-left ScrollBar's
    # handle where it puts it, and an ImageData whose script grew its size.
    'framework-1106|framework-1106.dil|framework_1106_dtest.cpp',
    # R1110Canvas, R1110Window, R1110Tap, R1110Held -- the minor items of the
    # whole-DIL review of 2026-11-10: a Canvas colour with a NaN or infinite
    # number is ignored, a window number past an int is saturated, and a held
    # TapHandler wants only its long-press frame unless timeHeld is shown.
    'framework-1110|framework-1110.dil|framework_1110_dtest.cpp',
    # R1114cTable, R1114cSides, R1114cBar, R1114cPropagate -- the review of
    # 2026-11-14c: a TableView that any key edits takes a letter past ASCII,
    # an alias reads as its property does (Drag.active, Layout.fillWidth,
    # LayoutMirroring.enabled, contentHeight) and one side's padding or margin
    # never given as what all four have, a mouse over a faded ScrollBar brings
    # it back, and a click handed on passes a text field by.
    'framework-1114c|framework-1114c.dil|framework_1114c_dtest.cpp',
    # R1115Parity, R1115Raf, R1115Popups, R1115Layers, R1115StateRest -- the
    # review of 2026-11-15: a page of controls is the same driven by a mouse or
    # a finger, at any scale and on a machine up for weeks; Tab's order; a
    # SpinBox clicked on its number has the focus; requestAnimationFrame's time
    # counts from the first frame; popups over each other say their signals in
    # turn, a modal one keeps presses from the popups under it, and the one
    # seen at a point is the one that hears it; a state leaves for the height
    # binding wherever the anchor line is.
    'framework-1115|framework-1115.dil|framework_1115_dtest.cpp',
    # R1115bSleep, R1115bLater -- the second review of 2026-11-15: a host that
    # sleeps until DIL asks for a frame shows what one drawing every frame
    # shows, over random histories of four pages (handlers and lists, controls
    # and pages, views and popups, signals and created pieces) and one thing at
    # a time: a value handed on by on<P>Changed arrives, a Button's autoRepeat
    # keeps its beat, a Timer another's handler set running runs, what a closed
    # drawer uncovers under the mouse is hovered; and a created piece runs what
    # it queued with Dil.callLater(), whoever made it.
    'framework-1115b|framework-1115b.dil|framework_1115b_dtest.cpp',
    # R1116Two -- the review of 2026-11-16: a window is the same whatever goes
    # on in another window of the program -- one history of taps, drags and keys
    # alone, and again beside a second screen taking touches, cancels and keys
    # of its own (a cancel there let go of what a finger held here).
    'framework-1116|framework-1116.dil|framework_1116_dtest.cpp',

    # FastTextures -- a popup's frame that rewrites a texture the kept list
    # samples makes the next fast frame refuse; a new glyph leaves the atlas
    # page's version alone (2026-10-28).
    '..\runtime-fast-frames|fast-test.dil|fast_textures_dtest.cpp',

    # Pixels from a real GL frame against the reference:
    # BoxShadow -- RectangularShadow, Layer.Shadow, shadow-only MultiEffect and
    # Canvas shadows, and which still need a layer.
    '..\runtime-visuals|box-shadow.dil|box_shadow_dtest.cpp',
    # Render -- the rendering reviews of 2026-10-24..26: gradients, transforms,
    # layers, Canvas, gradient items, borders, Image, dashes, BorderImage.
    '..\runtime-visuals|render-probe.dil|render_probe_dtest.cpp',
    # RenderReview -- the fourth pass of 2026-10-25: stencil fill rules, layers
    # on whole pixels, Layer.Shadow without a layer, halos, outlines.
    '..\runtime-visuals|render-review.dil|render_review_dtest.cpp',
    # SdfText -- distance-field text under a scale, its ink, faux bold
    # (sets a default face: restored at its end).
    '..\runtime-visuals|sdf-text.dil|sdf_text_dtest.cpp',
    # Hairline -- thin lines at every display scale (2026-11-15d): 1 dp lines
    # all as thick, square borders in whole pixels, a line on its box's edge.
    '..\runtime-visuals|hairline.dil|hairline_dtest.cpp',
    # StencilFill -- stencil-and-cover fills beside the CPU's triangles.
    '..\runtime-visuals|stencil-fill.dil|stencil_fill_dtest.cpp',
    # Cv1111 -- the Canvas against the reference's, 2026-11-11: a stroke that lies on
    # itself painted once (see-through, or under "lighter"), roundedRect()
    # left where the canvas leaves it.
    '..\runtime-visuals|canvas-1111-probe.dil|canvas_1111_probe_dtest.cpp',
    # Path1112 -- path elements against the reference path,2026-11-12: a
    # PathAngleArc swept past a turn, the point a rounded PathRectangle leaves,
    # an element after a PathSvg ending in "z".
    '..\runtime-visuals|path-1112-probe.dil|path_1112_probe_dtest.cpp',
    '..\runtime-visuals|image-1112-probe.dil|image_1112_probe_dtest.cpp',

    # Text (each sets Open Sans as the default face, or an app font: restored
    # at its end):
    # AppFont -- a plain Text follows a later font::set_app_font() (2026-10-24).
    '..\text-layout|app-font-probe.dil|app_font_probe_dtest.cpp',
    # KernInput -- the caret sits on kerned glyphs, TextEdit wraps as Text does.
    '..\text-layout|kern-input-probe.dil|kern_input_probe_dtest.cpp',
    # TextFeatures -- letter/word spacing, small caps, justify, fontSizeMode.
    '..\text-layout|text-features-probe.dil|text_features_probe_dtest.cpp',
    # TextReport1111 -- what a Text reports against the reference Quick, 2026-11-11:
    # contentWidth by name, truncated/lineCount of what is painted, implicitWidth
    # read from a function, a line cut anywhere without its hanging blank.
    '..\text-layout|text-report-1111-probe.dil|text_report_1111_probe_dtest.cpp'
)

& (Join-Path $PSScriptRoot 'dtest-run.ps1') -Name 'probes' -Bundle $probes -TestArgs $TestArgs
exit $LASTEXITCODE
