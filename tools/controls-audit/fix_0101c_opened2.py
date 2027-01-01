# Sixth audit (2027-01-01), API, `opened` written: open() and close() ask the
# popup whether it is up, not the property -- which, written, already says
# what is wanted (a ComboBox told `opened = true` found itself "open" and did
# nothing).
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls', 'common')

UP = 'dil::popup_for(&self).opened()'
edit(os.path.join(C, 'combo_box.dil'), [
    ('        if (self.opened()) return;\n        // No rows',
     '        if (%s) return;\n        // No rows' % UP),
])
edit(os.path.join(C, 'autocomplete_field.dil'), [
    ('        if (self.opened()) return;\n', '        if (%s) return;\n' % UP),
    ('        if (!self.opened()) return;\n', '        if (!%s && !self.opened()) return;\n' % UP),
])
edit(os.path.join(C, 'color_picker_palette.dil'), [
    ('        if control.inlineMode || control.opened || !control.enabled { return }\n',
     '        if control.inlineMode || control.dil_isUp() || !control.enabled { return }\n'),
])
for name in ('popup.dil', 'dialog.dil'):
    edit(os.path.join(C, name), [
        ('        if !control.opened {\n            aboutToShow()', '        if !control.dil_isUp() {\n            aboutToShow()'),
        ('        if control.opened {\n            aboutToHide()', '        if control.dil_isUp() {\n            aboutToHide()'),
        ('        if (!self.opened() && self.modal())\n', '        if (!p_.opened() && self.modal())\n'),
    ])
p = os.path.join(C, 'menu.dil')
edit(p, [('        const bool was_ = self.opened();\n', '        const bool was_ = %s;\n' % UP)], count=2)
edit(p, [
    ('''    function close() native {
        if (self.opened())
            self.emit_aboutToHide();
''',
     '''    function close() native {
        if (%s)
            self.emit_aboutToHide();
''' % UP),
])
print('opened guards edited')
