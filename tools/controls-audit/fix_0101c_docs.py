# Sixth audit (2027-01-01): what it added, said in the controls guide -- a
# paragraph at the foot of each control's section. Run for DIL's guide and,
# given rdil's folder, for its copy:
#   python fix_0101c_docs.py [<guide folder>]
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DOCS = sys.argv[1] if len(sys.argv) > 1 else os.path.normpath(os.path.join(HERE, '..', '..', 'docs', 'dil_controls'))

NOTES = [
    ('05-sliders-and-pickers.md', '## Tumbler',
     "`onActivated` (with `index`) is said when a person moves it -- a flick, a tap on a row, a key, "
     "the wheel -- and not when the app writes `currentIndex`, which `onCurrentIndexChanged` hears too."),
    ('05-sliders-and-pickers.md', '## TimePicker',
     "`showSeconds: true` adds the seconds: a third box, a third turn of the dial (`mode` is then "
     "`\"hour\"`, `\"minute\"` or `\"second\"`) and a third box to type in; `second` holds them. "
     "`minimumHour`, `minimumMinute`, `maximumHour` and `maximumMinute` are the earliest and the "
     "latest time a person can pick: a pick outside is brought to the nearer of the two, and the "
     "dial's numbers outside are greyed (a latest before the earliest is a span over midnight). "
     "`sideBySide: true` puts the boxes beside the dial instead of over it; a TimePickerDialog and a "
     "DatePickerDialog do the like by themselves in a window under 560 dp high and at least 600 wide "
     "(a phone on its side). A TimePickerDialog has the same `second`, `showSeconds` and the four "
     "limits."),
    ('06-indicators.md', '## ProgressBar',
     "`color` is the filled part's colour for one bar (a warning's red, say); left alone, it is "
     "the style's."),
    ('06-indicators.md', '## Toasts',
     "A ToastManager's toast may carry one thing to do: `toasts.show(\"Deleted\", Toast.Long, "
     "\"Undo\")` draws the word at the toast's end, and `onActionTriggered` (with `action`) hears "
     "the tap, which also puts the toast away. `actionColor` is the word's colour."),
    ('08-navigation.md', '## TabBar and TabButton',
     "`onActivated` (with `index`) is said when a person picks a tab -- a tap, the arrows, Home and "
     "End, the wheel -- and not when the app writes `currentIndex`. A NavigationBar, a "
     "NavigationRail, a NavigationSuite and a SwipeView (a swipe, the wheel, Ctrl+PageUp and "
     "PageDown) say the same."),
    ('09-popups-dialogs-menus.md', '## Popup',
     "`opened` may be written, or bound -- `opened: model.busy` -- on everything that opens: a "
     "Popup, a Dialog and the dialogs built on it (MessageDialog, ColorDialog, DatePickerDialog, "
     "TimePickerDialog), a Menu, a ComboBox, a ToolTip, a Drawer and a BottomSheet. True opens it "
     "and false closes it, as `open()` and `close()` do; closed by the person, it is false again "
     "(and a binding on it is replaced, as a choice replaces one on `currentIndex`). All of them "
     "say `opened()` and `closed()`; a BottomSheet says `aboutToShow()` and `aboutToHide()` too. "
     "A modal Popup or Dialog that opens while a finger or the mouse is down ends that press: the "
     "button under it says `canceled`, not `clicked`. A menu or a list that hangs from an element "
     "closes when that element is hidden (its page turned), and a ComboBox's list when the box is "
     "disabled."),
    ('09-popups-dialogs-menus.md', '## Dialog',
     "What a Dialog holds scrolls, between the title and the buttons, once it is taller than the "
     "window leaves for it; the buttons stay in sight. A content that fits is not moved, and one "
     "that scrolls itself (a ScrollView given a height) still does."),
    ('09-popups-dialogs-menus.md', '## FolderDialog',
     "`acceptText` and `rejectText` are `acceptLabel` and `rejectLabel` by the names a Dialog has "
     "them under; either may be written."),
    ('07-containers.md', '## ScrollView',
     "A Pane, a Frame, a GroupBox and a Page take their fill as `color` as well as `background`, "
     "the name a Dialog, a ToolBar and a Drawer have it under; a Label takes its ink as "
     "`textColor` as well as `color`, the name the buttons and the fields have it under. The older "
     "name follows the newer until it is written itself."),
]

done = 0
for name, head, text in NOTES:
    path = os.path.join(DOCS, name)
    if not os.path.exists(path):
        print('no %s' % path)
        continue
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    if text in s.replace('\r\n', '\n'):
        continue
    at = s.find(nl + head + nl)
    if at < 0 and s.startswith(head + nl):
        at = 0
    if at < 0:
        print('no "%s" in %s' % (head, name))
        continue
    end = s.find(nl + '## ', at + len(head) + len(nl))
    if end < 0:
        end = len(s.rstrip())
        s = s[:end] + nl + nl + text + nl
    else:
        s = s[:end].rstrip() + nl + nl + text + nl + s[end:]
    open(path, 'w', encoding='utf-8', newline='').write(s)
    done += 1
print('%d notes written in %s' % (done, DOCS))
