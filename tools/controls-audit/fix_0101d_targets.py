# Seventh audit's fixes (2027-01-01): small targets. Press areas that reach
# further than what is drawn (a SpinBox's - and +), the colour strips and swatches further apart on a
# phone so that each has a finger's room, and fluent's ToolButton as tall as
# its Button.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

K = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls')
C = os.path.join(K, 'common')

# SpinBox, the row look: the buttons are a Button tall in a box that is
# taller (material: 40 in 56); a press anywhere in the box's height is theirs.
edit(os.path.join(C, 'spin_box.dil'), [(
    """                flat: true
                hoverEnabled: control.hoverEnabled
                activeFocusOnTab: false
""",
    """                flat: true
                // Pressed anywhere in the box's height, not only on its own
                // (controls audit 2027-01-01g).
                dil_reachY: Math.max(0, (control.dil_boxHeight - Theme.buttonHeight) * 0.5 - Theme.buttonInset)
                hoverEnabled: control.hoverEnabled
                activeFocusOnTab: false
"""),
], count=2)

# (A DatePicker's head buttons are ToolButtons: they reach a finger's size on
# a phone already.)

# The hue and alpha strips: 20 dp drawn, a press 6 dp over and under. On a
# phone 14 dp, and the pickers leave 28 dp between two strips instead of 12.
edit(os.path.join(C, 'picker_slider.dil'), [(
    """    property real reach: 6
""",
    """    // On a phone the strip has a finger's 48 dp, and the pickers set their
    // strips 28 dp apart for it (controls audit 2027-01-01g).
    property real reach: Dil.platform.isMobile ? Math.max(6, (Theme.touchTarget - 20) * 0.5) : 6
"""),
])
edit(os.path.join(C, 'color_picker.dil'), [(
    """        width: fill
        height: content
        spacing: 12
        topPadding: 12
""",
    """        width: fill
        height: content
        // Twice a strip's reach: further apart on a phone (PickerSlider).
        spacing: Dil.platform.isMobile ? Math.max(12, Theme.touchTarget - 20) : 12
        topPadding: 12
"""),
])

# Swatches: 32 dp, 8 apart, pressed up to 3 dp outside. On a phone 16 apart.
for f in ('color_picker_palette.dil', 'color_picker_swatches.dil'):
    edit(os.path.join(C, f), [(
        """    property real spacing: 8
""",
        """    // (16 on a phone: with the press area that reaches half way to the next
    // swatch, each has a finger's room; controls audit 2027-01-01g.)
    property real spacing: Dil.platform.isMobile ? 16 : 8
"""),
    ])

edit(os.path.join(K, 'fluent', 'theme.dil'), [(
    """    property real  toolButtonMinHeight:         0       // hugs what it holds
""",
    """    // As tall as a Button: hugging its label it was 26 dp beside buttons of
    // 32 (controls audit 2027-01-01g).
    property real  toolButtonMinHeight:         buttonHeight
"""),
])
print('ok')
