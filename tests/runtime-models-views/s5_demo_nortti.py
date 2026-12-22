"""v9 stage 5 demo: the app builds without RTTI, so the logging block reads the
top row's first cell as the Text its delegate is known to hold."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

d = Patch('ui/main_screen.dil')
d.rep('''                    if (first && first->child_list() && !first->child_list()->empty())
                        if (auto* t = dynamic_cast<dil::Text*>(first->child_list()->front()))
                            name = t->text;''', '''                    // The delegate is a Rectangle holding one Text.
                    if (first && first->child_list() && !first->child_list()->empty())
                        name = static_cast<dil::Text*>(first->child_list()->front())->text;''')
d.save()
print('ok')
