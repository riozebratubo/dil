"""The README's Navigation section, after StackView's, and
the Known limits."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))
p = os.path.join(root, 'dil', 'README.md')
s = open(p, encoding='utf-8').read()
section = open(os.path.join(os.path.dirname(__file__), 'nav_readme_section.md'), encoding='utf-8').read()

anchor = "#### SwipeView and PageIndicator\n"
if "#### Navigation: routes and the Navigator" not in s:
    assert s.count(anchor) == 1
    s = s.replace(anchor, section + anchor, 1)

lim_anchor = """- `onBackPressed` is registered for at most four live components at once;
  more are not asked. A StackView on a page that is not shown still pops.
"""
lim_new = lim_anchor + """- Routes (`.nav`, the Navigator) take scalars and `list<int>`/`list<string>`,
  not enums or structs; a `path` has no query string and no optional
  parameters; one Navigator serves a table, in one window; popups and dialogs
  are not routes; `Nav.current` notices a stack hidden by something else only
  at the next stack change.
"""
if "Routes (`.nav`, the Navigator) take scalars" not in s:
    assert s.count(lim_anchor) == 1, 'limits'
    s = s.replace(lim_anchor, lim_new, 1)

open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
