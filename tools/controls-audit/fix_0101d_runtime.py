# Seventh audit's fixes (2027-01-01), the runtime's part: an EditableToolBar's
# pieces under its pinned end items are not told to a screen reader.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
R = os.path.join(ROOT, 'dil', 'runtime')

edit(os.path.join(R, 'dil_a11y.h'), [(
    """    bool           ignored = false;
};
""",
    """    bool           ignored = false;

    // Set by a control's own layout, never by a .dil: something is drawn over
    // the item, so it is not there to read or to tap -- an EditableToolBar's
    // piece under the end items pinned over a row too long for the bar
    // (controls audit 2027-01-01g). Left out of the tree as `ignored` is.
    bool           covered = false;
};
"""),
])

edit(os.path.join(R, 'dil_a11y.cpp'), [(
    """        if (a->ignored)
            return;
""",
    """        if (a->ignored || a->covered)
            return;
"""),
])

edit(os.path.join(R, 'dil_toolbar_impl.h'), [(
    """    if (!editing_)
    {
        if (edit_right_ != -1.0f)
        {
            edit_right_ = -1.0f;
            tell_();
        }
        return;
    }
    for (size_t i = 0; i < outlines_.size(); ++i)
""",
    """    // A piece whose middle is under the end items is not a screen reader's:
    // its box was told whole, and the tap a reader makes in the middle of it
    // pressed the end item drawn over it (controls audit 2027-01-01g).
    {
        const bool over = ba && ba->drawn;
        for (const std::vector<Item*>& items : placed_)
            for (Item* it : items)
                if (it && it->accessible)
                {
                    const float mid = it->frame.x + it->frame.w * 0.5f;
                    it->accessible->covered = over && (rtl_ ? mid < edge + gap : mid > edge - gap);
                }
    }
    if (!editing_)
    {
        if (edit_right_ != -1.0f)
        {
            edit_right_ = -1.0f;
            tell_();
        }
        return;
    }
    for (size_t i = 0; i < outlines_.size(); ++i)
"""),
])
print('ok')
