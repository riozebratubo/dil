"""Controls review 2026-12-25e, the shared controls' part that is not the focus
(fix_1225e_focus.py): mnemonics, a dialog's lone button, what a screen reader is
told, and the smaller behaviour fixes. Run once.
"""
from edit_lib import sub, report

C = "dil/controls/common/"

# ---- mnemonics: underlined in a menu's rows, Alt+letter on a menu bar -------------
sub(C + "item_delegate.dil", """            fontLetterSpacing: control.font_letterSpacing
            spacing: control.spacing
""", """            fontLetterSpacing: control.font_letterSpacing
            spacing: control.spacing
            // (a Menu's row underlines its mnemonic: MenuItem says when)
            showMnemonic: control.dil_showMnemonic
""")
sub(C + "menu_item.dil", """#include "dil/runtime/dil_mnemonic.h"
}
""", """#include "dil/runtime/dil_mnemonic.h"
#include "dil/runtime/dil_screen.h"
#include <cstring>
}
""")
sub(C + "menu_item.dil", """        dil_enterClicks: false
""", """        dil_enterClicks: false
        // The row's mnemonic ("&Copy": C) underlined while the keyboard is in
        // use, as a desktop's menu shows its access keys: the letter picked
        // the row (Menu.dil_typed) and nothing on the screen said which
        // letter (controls review 2026-12-25e).
        dil_showMnemonic: Dil.application.keyboardNavigation && control.dil_mnemonics()
""")
sub(C + "menu_item.dil", """    function dil_plain(t: string) -> string reads() native { return dil::mnemonic::shown(t); }
""", """    function dil_plain(t: string) -> string reads() native { return dil::mnemonic::shown(t); }
    // The Mac and iOS have no mnemonics (as Menu.dil_letter).
    function dil_mnemonics() -> bool reads() native {
        const char* os_ = dil::platform::os_name();
        return std::strcmp(os_, "osx") != 0 && std::strcmp(os_, "ios") != 0;
    }
""")
sub(C + "menu_bar_item.dil", """native {
#include "dil/runtime/dil_menubar.h"
}
""", """native {
#include "dil/runtime/dil_menubar.h"
#include "dil/runtime/dil_mnemonic.h"
#include "dil/runtime/dil_screen.h"
#include <cstring>
}
""")
sub(C + "menu_bar_item.dil", """    horizontalPadding: control.padding >= 0 ? control.padding : Theme.menuPadding + Theme.spacing
    // MenuBarItem: 12 above and below the label on a 40 x 40
    // background, and no shadow insets -- a Button's own (as
    // Material's 6 above and below) made the bar 52 tall.
    verticalPadding: control.padding >= 0 ? control.padding : 12
    topInset: 0
    bottomInset: 0
    minWidth: 40
""", """    horizontalPadding: control.padding >= 0 ? control.padding : Theme.menuPadding + Theme.spacing
    // The room a menu's own rows keep above and below their label (the
    // style's menuItemVerticalPadding: material2's 12, on a 40 x 40
    // background), and no shadow insets -- a Button's own (as Material's 6
    // above and below) made the bar 52 tall. It was 12 and 40 in every
    // style, a tall bar over a dense desktop style's 34 dp rows (controls
    // review 2026-12-25e).
    verticalPadding: control.padding >= 0 ? control.padding : Theme.menuItemVerticalPadding
    topInset: 0
    bottomInset: 0
    minWidth: Math.min(40, Theme.touchTarget)

    // Its mnemonic ("&File": F): Alt+F opens its menu, first row highlighted,
    // from anywhere in the window, and the letter is underlined while the
    // keyboard is in use -- a desktop's menu bar. There was neither (controls
    // review 2026-12-25e). Not on a host with a menu bar of its own, nor
    // where there are no mnemonics (the Mac, iOS).
    readonly property string dil_mnKey: control.dil_mnLetter(control.text)
    function dil_mnLetter(t: string) -> string reads() native {
        const char* os_ = dil::platform::os_name();
        if (dil::menubar::native() || std::strcmp(os_, "osx") == 0 || std::strcmp(os_, "ios") == 0)
            return std::string();
        return dil::mnemonic::letter(t);
    }
    dil_showMnemonic: control.dil_mnKey != "" && Dil.application.keyboardNavigation
    Shortcut {
        sequence: control.dil_mnKey != "" ? "Alt+" + control.dil_mnKey : ""
        enabled: control.dil_mnKey != "" && control.enabled
        onActivated: {
            control.forceActiveFocus()
            control.dil_openMenu(true)
        }
    }
""")

# ---- Dialog: a lone button is the default one ---------------------------------------
sub(C + "dialog.dil", """        for j in 0..control.leftButtons {
            let g = control.standardAt(true, j)
            if control.dil_accepting(g) { return g }
        }
        return 0
    }
""", """        for j in 0..control.leftButtons {
            let g = control.standardAt(true, j)
            if control.dil_accepting(g) { return g }
        }
        // No accepting one, and only one button at all -- a message's Close:
        // that one. Such a dialog opened with the keyboard on nothing and
        // Enter did nothing (controls review 2026-12-25e).
        if control.acceptText == "" && control.rejectText == "" && control.leftButtons + control.rightButtons == 1 {
            return control.rightButtons == 1 ? control.standardAt(false, 0) : control.standardAt(true, 0)
        }
        return 0
    }
""")

# ---- what a screen reader is told --------------------------------------------------
sub(C + "time_picker.dil",
    """    Accessible.description: "{control.shownHour()}:{control.pad(control.minute)}"
""", """    // (with the half of the day, in 12-hour mode: "07:30" was two times)
    Accessible.description: control.shownHour() + ":" + control.pad(control.minute)
                            + (control.is24Hour ? "" : " " + (control.pm ? dTr("PM") : dTr("AM")))
""")
sub(C + "page_indicator.dil", """    Accessible.role: Accessible.StaticText
""", """    // One that answers presses and keys is said as what is adjusted, not as
    // words to read.
    Accessible.role: control.interactive ? "Slider" : "StaticText"
""")
sub(C + "text_field.dil",
    """    Accessible.description: control.echoMode == "Normal" ? control.text : ""
""", """    // `invalid` is said, not only drawn (the box's colour was all there was).
    Accessible.description: control.echoMode != "Normal" ? (control.invalid ? dTr("Invalid entry") : "")
                          : control.invalid ? dTr("Invalid entry") + ". " + control.text : control.text
""")
sub(C + "text_area.dil",
    """    Accessible.description: edit.length > 2000 ? control.text.slice(0, 2000) : control.text
""", """    // `invalid` is said, not only drawn.
    Accessible.description: (control.invalid ? dTr("Invalid entry") + ". " : "")
                            + (edit.length > 2000 ? control.text.slice(0, 2000) : control.text)
""")
sub(C + "group_box.dil", """                id: caption
                text: control.title
""", """                id: caption
                text: control.title
                // Said as a heading: what the controls under it are about.
                Accessible.role: Accessible.Header
""")

# ---- SwipeDelegate: no patch of Theme.surface on a pane of another colour -----------
sub(C + "swipe_delegate.dil",
    """    property color background: control.highlighted ? Theme.delegateHighlight : Theme.surface
""", """    // At rest the row is clear, as an ItemDelegate is, and shows what it lies
    // on; only while it is slid aside (or on its way) is it the surface's
    // colour, which is what hides the sides behind it. It was Theme.surface
    // always: a patch of another colour on a Pane, a dialog or a grouped list
    // in the styles whose panes are not their surface (controls review
    // 2026-12-25e).
    property color background: control.highlighted ? Theme.delegateHighlight
                             : control.swipe_position != 0 || control.swiping ? Theme.surface : "#00000000"
""")

# ---- SpinBox: as wide as its widest text, not only its two ends' ---------------------
sub(C + "spin_box.dil",
    """        text: control.textFromValue(control.from, "") + "\\n" + control.textFromValue(control.to, "")
""", """        text: control.dil_widestText(control.from, control.to)
""")
sub(C + "spin_box.dil", """    // increase() and decrease(): a step toward""",
    """    // The texts the box may show, a line each, for `widest` to measure: every
    // value of a short range (up to 64: a textFromValue of names, whose
    // longest is rarely an end), the two ends of a long one.
    function dil_widestText(from: int, to: int) -> string {
        let lo: int = Math.min(from, to)
        let hi: int = Math.max(from, to)
        if hi * 1.0 - lo > 63 {
            return control.textFromValue(from, "") + "\\n" + control.textFromValue(to, "")
        }
        var lines: string = control.textFromValue(lo, "")
        var v: int = lo
        while v < hi {
            v = v + 1
            lines = lines + "\\n" + control.textFromValue(v, "")
        }
        return lines
    }

    // increase() and decrease(): a step toward""")

# ---- AutocompleteField: Page keys in the list; a text written from outside refilters --
sub(C + "autocomplete_field.dil", """    Keys.onUpPressed: {
        accepted = false
        if control.opened {""", """    // Page Up and Page Down in the open list: a screenful, one row short, as a
    // ComboBox's list takes them (a long list was a row a press).
    Keys.onPressed: {
        if (key == Dil.Key_PageUp || key == Dil.Key_PageDown) && control.opened && control.suggestions.length > 0 {
            let viewH: real = rowsView.height > 0 ? rowsView.height : control.dil_listWant - Theme.comboPopupPadding * 2
            let page: int = Math.max(1, Math.floor(viewH / Math.max(1, control.rowHeight)) - 1)
            let from: int = Math.max(0, control.highlightedIndex)
            control.highlight(key == Dil.Key_PageUp ? from - page : from + page)
            accepted = true
        }
    }
    Keys.onUpPressed: {
        accepted = false
        if control.opened {""")
sub(C + "autocomplete_field.dil", """    function dil_refilter() {
        let rows: list<string> = []""", """    // The text the rows were last worked out for: one written from outside
    // (`field.text = ...`, clear()) is no edit, and the rows stayed those of
    // the text before it until the next key (controls review 2026-12-25e).
    property string dil_filteredFor: ""
    readonly property string dil_text: field.text
    onDil_textChanged: { if control.dil_text != control.dil_filteredFor { control.dil_refilter() } }

    function dil_refilter() {
        control.dil_filteredFor = control.text
        let rows: list<string> = []""")

# ---- PullToRefresh and SwipeView: a way in for a keyboard ---------------------------
sub(C + "pull_to_refresh.dil", """    slot indicator: indicatorHolder
""", """    // F5, or Ctrl+R, with the keyboard on anything inside: the refresh a pull
    // asks for, where there is no finger to pull with (a mouse's wheel stops
    // at the list's top; controls review 2026-12-25e). Nothing while one runs.
    Keys.onPressed: {
        if (key == Dil.Key_F5 || (key == Dil.Key_R && modifiers == Dil.ControlModifier))
           && !isAutoRepeat && control.enabled {
            if !control.refreshing { control.refresh() }
            accepted = true
        }
    }

    slot indicator: indicatorHolder
""")
sub(C + "swipe_view.dil", """    width: fill
    height: fill

    Flickable {
        id: flick""", """    width: fill
    height: fill

    // Ctrl+Page Down and Ctrl+Page Up, with the keyboard on anything in a
    // page: the next page and the one before, as tabs are walked on a desktop.
    // Only a swipe (or a TabBar beside it) turned the pages (controls review
    // 2026-12-25e). Taken only when there is a page that way.
    Keys.onPressed: {
        if (key == Dil.Key_PageDown || key == Dil.Key_PageUp) && modifiers == Dil.ControlModifier
           && control.interactive {
            let to: int = control.currentIndex + (key == Dil.Key_PageDown ? 1 : -1)
            if to >= 0 && to < control.count {
                control.setCurrentIndex(to)
                accepted = true
            }
        }
    }

    Flickable {
        id: flick""")

# ---- TabBar: a row that scrolls says so at its ends ---------------------------------
sub(C + "tab_bar.dil", """    // The current tab brought into view when the row scrolls""",
    """    // More tabs than the bar shows: the end there are more at fades into the
    // bar's colour, so a row that scrolls looks like one -- it was cut clean
    // at the edge, as a row that ends there is (controls review 2026-12-25e).
    readonly property real dil_scrollRoom: Math.max(0, control.dil_contentW - control.dil_viewW)
    Rectangle {
        visible: control.dil_scrolls && scroller.contentX > 0.5
        x: scroller.x
        y: scroller.y
        width: Math.min(24, scroller.width * 0.25)
        height: scroller.height
        gradient: Gradient {
            angle: 90
            GradientStop { position: 0; color: control.color }
            GradientStop { position: 1; color: Dil.alpha(control.color, 0) }
        }
    }
    Rectangle {
        visible: control.dil_scrolls && scroller.contentX < control.dil_scrollRoom - 0.5
        x: scroller.x + scroller.width - width
        y: scroller.y
        width: Math.min(24, scroller.width * 0.25)
        height: scroller.height
        gradient: Gradient {
            angle: 90
            GradientStop { position: 0; color: Dil.alpha(control.color, 0) }
            GradientStop { position: 1; color: control.color }
        }
    }

    // The current tab brought into view when the row scrolls""")

# ---- DatePicker: the month and its year in the language's order ----------------------
sub(C + "date_picker.dil", """    // The month that holds `d` on screen.
    function showDate(d: date) {""", """    // A month and its year as the language orders them: where its long date
    // begins with the year (1999年11月22日, 1999. november 22.) the year leads,
    // with what that date writes between the two; elsewhere "November 1999".
    // It was the month and then the year in every language (controls review
    // 2026-12-25e).
    readonly property string dil_longSample: Dil.formatDate(Date.ymd(1999, 10, 22), Locale.LongFormat)
    function dil_monthYear(m: int, y: int) -> string {
        let sample: string = control.dil_longSample.trim()
        if !sample.startsWith("1999") { return "{Date.monthName(m)} {y}" }
        let at: int = sample.indexOf(Date.monthName(10))
        if at < 4 { return "{y} {Date.monthName(m)}" }
        return "{y}" + sample.slice(4, at) + Date.monthName(m)
    }

    // The month that holds `d` on screen.
    function showDate(d: date) {""")
sub(C + "date_picker.dil",
    """                                                : "{Date.monthName(control.shownMonth)} {control.shownYear}"
""", """                                                : control.dil_monthYear(control.shownMonth, control.shownYear)
""")
sub(C + "date_picker.dil",
    """                                               : "{Date.monthName(control.shownMonth)} {control.shownYear}"
""", """                                               : control.dil_monthYear(control.shownMonth, control.shownYear)
""")

# ---- Dial: the halo on the needle's end, the style's focus ring ----------------------
sub(C + "dial.dil", """            pressed: control.pressed
            hovered: control.hovered
            focused: control.visualFocus""", """            pressed: control.pressed
            hovered: control.handleHovered
            focused: control.visualFocus""")
sub(C + "dial.dil", """    property real size: Theme.dialSize
""", """    // The pointer on the needle's end (or the dial held): what the face's
    // halo shows, as a Slider's handleHovered. Told `hovered`, the halo came
    // up with the pointer anywhere on the dial (controls review 2026-12-25e).
    // The end is where DialFace draws it: 0.85 of the ring out from the middle.
    readonly property real dil_tipR: (Math.min(control.width, control.height) - Theme.dialStroke) * 0.5 * 0.85
    readonly property real dil_tipX: control.width * 0.5 + control.dil_tipR * Math.sin(control.angle * Math.PI / 180)
    readonly property real dil_tipY: control.height * 0.5 - control.dil_tipR * Math.cos(control.angle * Math.PI / 180)
    readonly property real dil_tipReach: Math.max(Theme.dialStroke * 5, Theme.touchTarget) * 0.5
    readonly property bool handleHovered: area.pressed ? control.dil_taken
        : control.hovered && (area.mouseX - control.dil_tipX) * (area.mouseX - control.dil_tipX)
                             + (area.mouseY - control.dil_tipY) * (area.mouseY - control.dil_tipY)
                             <= control.dil_tipReach * control.dil_tipReach

    property real size: Theme.dialSize
""")
sub(C + "dial_face.dil", """    Rectangle {
        x: art.cx - art.edge * 0.5
        y: art.cy - art.edge * 0.5
        width: art.edge
        height: art.edge
        visible: art.focused
        color: "#00000000"
        radius: art.edge * 0.5
        border.width: 2
        border.color: art.fill
    }
""", """    // The style's ring, outside the track: a line in the value's own colour
    // along the track's edge was lost on the arc it lay on (controls review
    // 2026-12-25e).
    FocusRing {
        x: art.cx - art.edge * 0.5
        y: art.cy - art.edge * 0.5
        width: art.edge
        height: art.edge
        shown: art.focused && art.active
        cornerRadius: art.edge * 0.5
    }
""")

# ---- PickerHandle: a focus ring that shows on any colour -----------------------------
sub(C + "picker_handle.dil", """        border.width: root.pressed ? 4 : 3
        border.color: root.focused ? Theme.accent : "#ffffff"
    }
""", """        border.width: root.pressed ? 4 : 3
        border.color: "#ffffff"
    }
    // The keyboard's ring, outside the white one: in the accent alone, the
    // handle's own ring vanished on a colour near the accent (controls review
    // 2026-12-25e). The white ring keeps it apart from whatever is under it.
    Rectangle {
        visible: root.focused
        x: -3
        y: -3
        width: 24
        height: 24
        radius: 12
        color: "transparent"
        border.width: 2
        border.color: Theme.accent
    }
""")
sub(C + "picker_handle.dil", """colour the picker has (`handleColor`, clear on a slider). The ring takes the
// accent colour while the picker has the keyboard focus, and thickens while it
// is pressed.""", """colour the picker has (`handleColor`, clear on a slider). A second ring in the
// accent colour is drawn round it while the picker has the keyboard focus, and
// the white one thickens while it is pressed.""")

# ---- CodeView: a mouse dragged over the lines selects them --------------------------
sub(C + "code_view.dil", """                MouseArea {
                    anchors.fill: parent
                    onClicked: (mouse) => {
                        control.forceActiveFocus()
                        control.dil_select(line, (mouse.modifiers & Dil.ShiftModifier) != 0)
                        control.lineClicked(line)
                    }
""", """                MouseArea {
                    id: rowArea
                    anchors.fill: parent
                    // A mouse dragged down or up the lines selects them, from
                    // the line it was pressed on to the one it is over (only
                    // Shift+click made a range; controls review 2026-12-25e).
                    // A finger's drag is the list's scroll, as before.
                    onPressed: { rowArea.preventStealing = rowArea.pressedByMouse }
                    onPositionChanged: (mouse) => {
                        if rowArea.pressed && rowArea.pressedByMouse {
                            let to = Math.max(1, Math.min(control.lines.length,
                                                          line + Math.floor(mouse.y / control.lineHeight)))
                            if !control.dil_dragSel {
                                if to == line { return }
                                control.forceActiveFocus()
                                control.dil_select(line, false)
                                control.dil_dragSel = true
                            }
                            if to != control.selectedLine {
                                control.dil_select(to, true)
                                control.dil_keepInView(to)
                            }
                        }
                    }
                    onReleased: { rowArea.preventStealing = false }
                    onCanceled: { rowArea.preventStealing = false; control.dil_dragSel = false }
                    onClicked: (mouse) => {
                        // (the release that ends a drag is no click on a line)
                        if control.dil_dragSel {
                            control.dil_dragSel = false
                            return
                        }
                        control.forceActiveFocus()
                        control.dil_select(line, (mouse.modifiers & Dil.ShiftModifier) != 0)
                        control.lineClicked(line)
                    }
""")
sub(C + "code_view.dil", """    property int dil_anchor: 0
    property int dil_anchorEnd: 0
""", """    property int dil_anchor: 0
    property int dil_anchorEnd: 0
    // A mouse's drag over the lines has made a range (the row's MouseArea).
    property bool dil_dragSel: false
""")

report()
