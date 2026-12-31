"""The by-hand part of the second controls audit of 2026-12-31: the shared controls.

Exact replacements (edit_lib keeps each file's line endings); a miss is printed.
Run once, on the tree as it was at the audit.
"""
from edit_lib import sub, report

C = "dil/controls/common/"

# ---- one rule for a step taken off the grid -----------------------------------
sub(C + "range_base.dil", """    // A step: `stepSize`, or a tenth""", """    // Where a key, a Page key or a notch lands, `along` from `v`: on a step
    // when there are steps. One rule for the three controls and for every
    // key -- from 0.25 on steps of 0.1 a Slider's arrow went to 0.3, a
    // RangeSlider's to 0.35 and a Slider's Page Up to 0.45 (controls audit
    // 2026-12-31).
    function dil_landing(v: real, along: real) -> real {
        return control.snapped(v + (control.to >= control.from ? along : -along))
    }

    // A step: `stepSize`, or a tenth""")
sub(C + "value_base.dil", """        let step: real = control.dil_step()
        let want: real = control.value + (control.to >= control.from ? by : -by) * step
        control.set(control.stepSize > 0 ? control.snapped(want) : want)
""", """        control.set(control.dil_landing(control.value, by * control.dil_step()))
""")
sub(C + "value_base.dil", """        control.set(control.value + (control.to >= control.from ? by : -by) * page)
""", """        control.set(control.dil_landing(control.value, by * page))
""")
sub(C + "range_slider.dil", """    function dil_moveKeyed(along: real) {
        let d: real = control.to >= control.from ? along : -along
""", """    // On a step when there are steps, as a Slider's keys land (dil_landing).
    function dil_moveKeyed(along: real) {
""")
sub(C + "range_slider.dil", "Math.min(control.dil_hi, control.first_value + d))",
    "Math.min(control.dil_hi, control.dil_landing(control.first_value, along)))")
sub(C + "range_slider.dil", "Math.min(control.dil_hi, control.second_value + d))",
    "Math.min(control.dil_hi, control.dil_landing(control.second_value, along)))")

# ---- Dial: the wheel goes round with `wrap`, as the keys do -------------------
sub(C + "dial.dil", """            onTurned: { if !area.pressed { control.dil_wheel(notches, whole) } }
        }
    }
""", """            onTurned: { if !area.pressed { control.dil_wheelTurn(notches, whole) } }
        }
    }
    // With `wrap` the wheel goes on round the gap, as a finger and the keys
    // do; it stopped at the ends (controls audit 2026-12-31).
    function dil_wheelTurn(notches: real, whole: int) {
        if !control.enabled || notches == 0 { return }
        let by: int = notches > 0 ? 1 : -1
        if !control.wrap {
            control.dil_wheel(notches, whole)
        } else if control.stepSize > 0 {
            for i in 0..Math.abs(whole) { control.dil_keyTurn(by) }
        } else if control.value == (by > 0 ? control.to : control.from) {
            control.dil_keyTurn(by)
        } else {
            control.dil_wheel(notches, whole)
        }
    }
""")

# ---- SwipeDelegate: Return and Enter click, as an ItemDelegate's do ----------
sub(C + "swipe_delegate.dil", """            control.pressed()
            accepted = true
        } else if (key == Dil.Key_Left""", """            control.pressed()
            accepted = true
        } else if (key == Dil.Key_Return || key == Dil.Key_Enter) && !isAutoRepeat && control.enabled
                  && (modifiers == Dil.NoModifier || modifiers == Dil.KeypadModifier) {
            // Return and Enter are the tap too, as on an ItemDelegate beside
            // it (controls audit 2026-12-31).
            if control.swipe_position == 0 { control.clicked() } else { control.swipeClose() }
            accepted = true
        } else if (key == Dil.Key_Left""")

# ---- TimePicker: + and - step the box they are typed on ----------------------
for box, step in (("hour", "stepHour"), ("minute", "stepMinute")):
    sub(C + "time_picker.dil", """                    Keys.onSpacePressed:  { control.mode = "%s"; accepted = true }
""" % box, """                    // This box's own, whatever the dial shows: they went on to
                    // the picker's, which steps the dial's (controls audit
                    // 2026-12-31).
                    Keys.onPressed: {
                        if key == Dil.Key_Plus || key == Dil.Key_Minus {
                            control.%s(key == Dil.Key_Plus ? 1 : -1)
                            accepted = true
                        }
                    }
                    Keys.onSpacePressed:  { control.mode = "%s"; accepted = true }
""" % (step, box))
sub(C + "time_picker.dil", """    readonly property real dil_disc: 48 * control.dil_k
""", """    // Smaller on the 24-hour clock's inner ring, whose numbers stand closer:
    // at 48 it lay over the two beside the one picked (controls audit
    // 2026-12-31).
    readonly property real dil_disc: (control.mode == "hour" && control.innerHour ? 32 : 48) * control.dil_k
""")

# ---- TextArea: the text as far from the foot as from the top -----------------
sub(C + "text_area.dil", """                         (Theme.textFieldMinHeight - control.dil_lineHeight) * 0.5)
""", """                         (Theme.textFieldMinHeight - control.dil_lineHeight) * 0.5)
    // The foot's is the top's: at the style's own, a third of it, the text of
    // an area sized to it sat low in its box (controls audit 2026-12-31).
    bottomPadding: control.topPadding
""")
sub(C + "text_area.dil", """    // foot's; the top is where""", """    // foot's too once written; the top is where""")
sub(C + "text_area.dil", """Math.max(0, Math.min(control.topPadding, control.bottomPadding))
""", """Math.max(0, Math.min(control.verticalPadding,
                                                                        Math.min(control.topPadding, control.bottomPadding)))
""")

# ---- the accent where it is ink ----------------------------------------------
for f in ("text_area.dil", "text_field.dil"):
    sub(C + f, """    readonly property color dil_accent: control.invalid ? Theme.error : control.Material_accent
""", """    readonly property color dil_accent: control.invalid ? Theme.error : control.dil_ink
    // The style's accent as the outline and the label draw it: the shade of
    // it that reads on the surface (material2's teal is 1.8:1 on white;
    // controls audit 2026-12-31). One a screen gives is drawn as given.
    readonly property color dil_ink: Dil.colorEqual(control.Material_accent, Theme.accent) ? Theme.accentInk
                                                                                          : control.Material_accent
""")
sub(C + "text_area.dil", "control.floated && edit.activeFocus ? control.Material_accent : control.placeholderColor",
    "control.floated && edit.activeFocus ? control.dil_ink : control.placeholderColor")
sub(C + "text_field.dil", "control.floated && field.activeFocus ? control.Material_accent : control.placeholderColor",
    "control.floated && field.activeFocus ? control.dil_ink : control.placeholderColor")
sub(C + "bottom_sheet.dil", "keyed ? Theme.accent :", "keyed ? Theme.accentInk :")
sub(C + "code_view.dil", "property color  arrowColor: Theme.accent\n", "property color  arrowColor: Theme.accentInk\n")
sub(C + "color_picker_swatches.dil", "keyed ? Theme.accent :", "keyed ? Theme.accentInk :")
sub(C + "combo_box.dil", "(i == control.currentIndex ? Theme.accent : Theme.onSurface)",
    "(i == control.currentIndex ? Theme.accentInk : Theme.onSurface)")
for f in ("focus_ring.dil", "picker_handle.dil"):
    sub(C + f, "border.color: Theme.accent\n", "border.color: Theme.accentInk\n")
sub(C + "tumbler_background.dil", "color: Theme.accent\n", "color: Theme.accentInk\n", 0)

# ---- CodeView: the current line's arrow is drawn, not a glyph ----------------
sub(C + "code_view.dil", """            Text {
                visible: line == control.currentLine
                x: control.gutterWidth - control.arrowWidth
                width: control.arrowWidth
                height: control.lineHeight
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: "▶"
                font.pixelSize: control.fontSize * 0.8
                color: control.arrowColor
            }
""", """            // Drawn: as the glyph it was, a font without it showed a box
            // (controls audit 2026-12-31).
            Shape {
                visible: line == control.currentLine
                width: control.fontSize * 0.6
                height: control.fontSize * 0.7
                x: control.gutterWidth - control.arrowWidth + (control.arrowWidth - width) * 0.5
                y: (control.lineHeight - height) * 0.5
                ShapePath {
                    strokeColor: "#00000000"
                    fillColor: control.arrowColor
                    startX: 0
                    startY: 0
                    PathLine { x: control.fontSize * 0.6; y: control.fontSize * 0.35 }
                    PathLine { x: 0; y: control.fontSize * 0.7 }
                }
            }
""")

# ---- LoadingIndicator: a round container whatever box it is given ------------
sub(C + "loading_indicator.dil", """        anchors.fill: parent
        radius: Math.min(width, height) * 0.5
""", """        // Round in the middle of whatever box it is given: filling one a
        // layout stretched, it was a pill (controls audit 2026-12-31).
        anchors.centerIn: parent
        width: Math.min(control.width, control.height)
        height: Math.min(control.width, control.height)
        radius: Math.min(control.width, control.height) * 0.5
""")
sub(C + "loading_indicator.dil", """        duration: 390
""", """        duration: Theme.reduceMotion ? 0 : 390
""")
sub(C + "loading_indicator.dil", """            running: control.dil_spinning
            loops""", """            // Reduced motion: it changes shape, which says it is busy, and
            // neither turns nor morphs.
            running: control.dil_spinning && !Theme.reduceMotion
            loops""")

# ---- ColorDialog: its buttons as every other dialog's ------------------------
sub(C + "color_dialog.dil", """                    flat: true
                    highlighted: yes
""", """                    flat: true
""", 0)

# ---- AutocompleteField: the card's lower margin is no row --------------------
sub(C + "autocomplete_field.dil", """        let y: real = control.dil_hy - Theme.comboPopupPadding + rowsView.contentY
        if y < 0 { return }
        let i: int = Math.floor(y / control.rowHeight)
""", """        // On the card's margins the pointer is on no row, though one scrolled
        // out of sight would be there (as ComboBox's; controls audit 2026-12-31).
        let y: real = control.dil_hy - Theme.comboPopupPadding
        if y < 0 || y >= rowsView.height || control.rowHeight <= 0 { return }
        let i: int = Math.floor((y + rowsView.contentY) / control.rowHeight)
""")

# ---- MenuBar: a colour of its own --------------------------------------------
sub(C + "menu_bar.dil", "property color color: Theme.menuColor", "property color color: Theme.menuBarColor")

# ---- SpinBox -----------------------------------------------------------------
sub(C + "spin_box.dil", """    // Outlined, it is a text field's text, as large as a TextField's.
    property real  fontSize: Theme.spinBoxOutlined ? Theme.inputFontSize : Theme.fontSize
""", """    // It is a text field's text, as large as a TextField's, in every style
    // (it was smaller in the filled ones; controls audit 2026-12-31).
    property real  fontSize: Theme.inputFontSize
""")
sub(C + "spin_box.dil", """    // The field's focus shows however it came, as a text field's; the box's own
    // only while the keyboard is in use (ButtonBase's visualFocus).
    readonly property bool visualFocus: field.activeFocus || (control.activeFocus && Dil.application.keyboardNavigation)
""", """    // An editable box's focus shows however it came, as a text field's; any
    // other's only while the keyboard is in use (ButtonBase's visualFocus) --
    // a click on its number gives the read-only field the focus, and that
    // drew the ring (controls audit 2026-12-31).
    readonly property bool visualFocus: (control.editable && field.activeFocus)
                                        || (control.activeFocus && Dil.application.keyboardNavigation)
""")
sub(C + "spin_box.dil", """    // The look's own background: only the one the style draws is built.
    // Stacked, it is the number's box between the two buttons.
""", """    // A box of its own, where a screen gives `background` or `cornerRadius`
    // (not in the outlined look, which has no fill to give).
    readonly property bool dil_ownBox: !control.outlined
        && (!Dil.colorEqual(control.background, Theme.spinBoxColor) || control.cornerRadius != Theme.smallRadius)
    // Hovered anywhere on it, its two buttons included.
    readonly property bool hovered: control.hoverEnabled && boxHover.hovered
    HoverHandler { id: boxHover }

    // The background: the style's text field box, the one a TextField and a
    // ComboBox beside it have, with its fill, its line, its hover, its focus
    // and its disabled look; only the one that is drawn is built. (The filled
    // looks had a box of their own that matched neither, and none showed a
    // hover; controls audit 2026-12-31.)
    // Stacked, it is the number's box between the two buttons.
""")
sub(C + "spin_box.dil", """        if !control.outlined {
            Rectangle {""", """        if control.dil_ownBox {
            Rectangle {""")
sub(C + "spin_box.dil", """        if !control.outlined {
            FocusRing {""", """        if control.dil_ownBox {
            FocusRing {""")
sub(C + "spin_box.dil", """        if control.outlined {
            TextFieldBox {""", """        if !control.dil_ownBox {
            TextFieldBox {""")
sub(C + "spin_box.dil", """                hovered: false
                active: control.enabled
""", """                hovered: control.hovered
                active: control.enabled
""")

# ---- SegmentedButton ---------------------------------------------------------
sub(C + "segment_background.dil", """    // The chosen segment's fill rather than the whole row's.
    property bool  chosen: false
""", """    // The chosen segment's fill rather than the whole row's.
    property bool  chosen: false
    // The veil of a segment under the pointer or held, in the chosen one's shape.
    property bool  veil: false
    // Off, `fill` is the greyed one already.
    property bool  active: true
""")
sub(C + "segmented_button.dil", """// Drawn from the style's own button colours (every style's Theme has them):
// the row as a button (buttonColor, buttonTextColor), the chosen segment as a
// checked one (checkedButtonColor, checkedButtonTextColor), the round of the
// style's buttons on the row's outer corners only.
""", """// Drawn from the style's own button colours (every style's Theme has them):
// the row as a button (segmentColor, which is buttonColor where that shows on
// the page, and buttonTextColor), the chosen segment as a checked one
// (segmentChosenColor, checkedButtonTextColor), the round of the style's
// buttons on the row's outer corners only. Disabled, it takes the disabled
// buttons' colours.
""")
sub(C + "segmented_button.dil", """    opacity: control.enabled ? 1.0 : 0.5
""", "")
sub(C + "segmented_button.dil", """        height: parent.height
        fill: Theme.buttonColor
        cornerRadius: control.cornerRadius
""", """        height: parent.height
        // (its colours, not an opacity over the lot: that greyed each part on
        // its own, and the row showed through the chosen segment; controls
        // audit 2026-12-31)
        fill: control.enabled ? Theme.segmentColor : Theme.disabledButtonColor
        active: control.enabled
        cornerRadius: control.cornerRadius
""")
sub(C + "segmented_button.dil", """                // Hovered (not the chosen one).
                Rectangle {
                    visible: segArea.containsMouse && !seg.chosen && control.enabled
                    anchors.fill: parent
                    anchors.margins: 2
                    radius: Math.max(0, control.cornerRadius - 2)
                    // The label's ink at the style's hover strength: the
                    // flat checked fill it used to borrow is clear in some
                    // styles (materialp), and nothing showed (controls
                    // review 2026-12-25).
                    color: Dil.alpha(Theme.buttonTextColor, Theme.hoveredOpacity)
                }

                // Held down (not the chosen one: a press there does nothing).
                Rectangle {
                    visible: segArea.pressed && segArea.containsMouse && !seg.chosen
                    anchors.fill: parent
                    anchors.margins: 2
                    radius: Math.max(0, control.cornerRadius - 2)
                    color: Dil.alpha(Theme.buttonTextColor, 0.12)
                }
""", """                // Hovered or held down (not the chosen one: a press there does
                // nothing), in the shape it has once chosen: square inside the
                // row, round at its ends (a rounded box of its own on every
                // segment; controls audit 2026-12-31).
                SegmentBackground {
                    visible: segArea.containsMouse && !seg.chosen && control.enabled
                    anchors.fill: parent
                    veil: true
                    cornerRadius: control.cornerRadius
                    leftEnd: seg.leftEnd
                    rightEnd: seg.rightEnd
                    // The label's ink at the style's hover strength: the
                    // flat checked fill it used to borrow is clear in some
                    // styles (materialp), and nothing showed (controls
                    // review 2026-12-25). Held, that and the style's press.
                    fill: Dil.alpha(Theme.buttonTextColor, segArea.pressed
                                    ? Theme.hoveredOpacity + Theme.pressedOpacity : Theme.hoveredOpacity)
                }
""")
sub(C + "segmented_button.dil", """                    fill: Theme.checkedButtonColor
""", """                    fill: control.enabled ? Theme.segmentChosenColor : Theme.checkedDisabledButtonColor
                    active: control.enabled
""")
sub(C + "segmented_button.dil", """                    color: Theme.buttonTextColor
                    opacity: 0.25
""", """                    color: control.enabled ? Theme.buttonTextColor : Theme.disabledButtonTextColor
                    opacity: 0.25
""")
sub(C + "segmented_button.dil", """                    color: seg.chosen ? Theme.checkedButtonTextColor : Theme.buttonTextColor
""", """                    color: !control.enabled ? (seg.chosen ? Theme.checkedDisabledButtonTextColor
                                                          : Theme.disabledButtonTextColor)
                         : seg.chosen ? Theme.checkedButtonTextColor : Theme.buttonTextColor
""")

report()
