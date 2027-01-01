# Sixth audit (2027-01-01), API: `activated(index)` -- "the user changed it",
# as a ComboBox and a SegmentedButton say -- on the Tumbler, the TabBar, the
# navigation bars and the SwipeView, which had only `onCurrentIndexChanged`
# (heard for what the app itself writes too).
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls', 'common')

SAID = '''    // activated(index): the user chose it -- %s -- as a
    // ComboBox's and a SegmentedButton's: not said for a `currentIndex` the
    // app writes (controls audit 2027-01-01f).
    callback activated(int index)
'''

# -- Tumbler ----------------------------------------------------------------
p = os.path.join(C, 'tumbler.dil')
edit(p, [
    ('    property int  currentIndex: 0\n',
     '    property int  currentIndex: 0\n' + SAID % 'a flick, a tap on a row, a key or the wheel'),
    ('                if !control.wrap && view.count > 0 && control.dil_listOn { control.currentIndex = view.currentIndex }\n',
     '''                if !control.wrap && view.count > 0 && control.dil_listOn && control.currentIndex != view.currentIndex {
                    control.currentIndex = view.currentIndex
                    control.activated(control.currentIndex)
                }
'''),
    ('                if control.wrap && ring.count > 0 { control.currentIndex = ring.currentIndex }\n',
     '''                if control.wrap && ring.count > 0 && control.currentIndex != ring.currentIndex {
                    control.currentIndex = ring.currentIndex
                    control.activated(control.currentIndex)
                }
'''),
    ('''        if n == currentIndex { return false }
        currentIndex = n
        return true
''',
     '''        if n == currentIndex { return false }
        currentIndex = n
        activated(n)
        return true
'''),
])
edit(p, [
    ('onClicked: { control.currentIndex = index; control.dil_clickFocus() }',
     'onClicked: { control.dil_tapRow(index); control.dil_clickFocus() }'),
], count=2)
edit(p, [
    ('    // Whether it moved.\n    function dil_step(by: int) -> bool {',
     '''    function dil_tapRow(i: int) {
        if i == control.currentIndex { return }
        control.currentIndex = i
        control.activated(i)
    }
    // Whether it moved.
    function dil_step(by: int) -> bool {'''),
])

# -- TabBar, NavigationBar / Rail / Suite -------------------------------------
PICK_OLD = '''                            { static_cast<decltype(&self)>(p_)->set_currentIndex(i_); });
'''
PICK_NEW = '''                            {
                                // A tab tapped, or picked with the arrows: the user's.
                                auto* bar_ = static_cast<decltype(&self)>(p_);
                                const bool moved_ = bar_->currentIndex() != i_;
                                bar_->set_currentIndex(i_);
                                if (moved_)
                                    bar_->emit_activated(i_);
                            });
'''
edit(os.path.join(C, 'navigation_bar_base.dil'), [
    ('    property int currentIndex: 0\n', '    property int currentIndex: 0\n' + SAID % 'a tap on an item, or the arrows'),
    (PICK_OLD, PICK_NEW),
])
edit(os.path.join(C, 'tab_bar.dil'), [
    ('    property int  currentIndex: 0\n',
     '    property int  currentIndex: 0\n' + SAID % 'a tap on a tab, the arrows, Home and End, or the wheel'),
    (PICK_OLD, PICK_NEW),
    ('''            if to >= 0 && to < control.count {
                control.currentIndex = to
                control.dil_focusTab(to)
''',
     '''            if to >= 0 && to < control.count {
                let moved: bool = control.currentIndex != to
                control.currentIndex = to
                if moved { control.activated(to) }
                control.dil_focusTab(to)
'''),
    ('        if to >= 0 && to < control.count { control.currentIndex = to }\n',
     '''        if to >= 0 && to < control.count {
            control.currentIndex = to
            control.activated(to)
        }
'''),
])

# -- SwipeView ----------------------------------------------------------------
edit(os.path.join(C, 'swipe_view.dil'), [
    ('    property int  currentIndex: 0\n    property bool interactive: true\n',
     '    property int  currentIndex: 0\n' + SAID % 'a swipe, the wheel, or Ctrl+PageUp and PageDown'
     + '    property bool interactive: true\n'),
    ('''        dil_put(dil_cx(here))
        currentIndex = to
        position = to
''',
     '''        dil_put(dil_cx(here))
        let moved: bool = currentIndex != to
        currentIndex = to
        position = to
        if moved { activated(to) }
'''),
    ('''            if to >= 0 && to < control.count {
                control.setCurrentIndex(to)
                accepted = true
''',
     '''            if to >= 0 && to < control.count {
                control.setCurrentIndex(to)
                control.activated(to)
                accepted = true
'''),
    ('''        if to > control.count - 1 { to = control.count - 1 }
        control.setCurrentIndex(to)
''',
     '''        if to > control.count - 1 { to = control.count - 1 }
        let moved: bool = control.currentIndex != to
        control.setCurrentIndex(to)
        if moved { control.activated(to) }
'''),
])
print('activated edited')
