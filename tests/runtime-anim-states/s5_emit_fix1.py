#!/usr/bin/env python3
"""v8 stage 5, emitter fix: `dirty_.set_all()` in a constructor also sets the
bits past the last slot, which no flush clears, so dil_pending_() looks at the
slots' own bits -- those of the level masks -- rather than at the whole word.
Applied once; see patch.py.
"""
from patch import edit

E = "dil/compiler/dil_emit.cpp"

edit(E, r'''        o << "\nbool " << c.name << "::dil_pending_() const\n{\n"
             "    if (dirty_.any() || layout_dirty_)\n        return true;\n";''',
     r'''        o << "\nbool " << c.name << "::dil_pending_() const\n{\n"
             "    if (layout_dirty_)\n        return true;\n"
             "    for (int l_ = 0; l_ <= " << g << "::kPasses; ++l_)\n"
             "        if (dirty_.intersects(" << g << "::kLevels[l_]))\n            return true;\n";''')

edit(E, r'''            o << "\nbool " << cls << "::dil_pending_() const\n{\n"
                 "    if (dirty_.any() || layout_dirty_)\n        return true;\n";''',
     r'''            o << "\nbool " << cls << "::dil_pending_() const\n{\n"
                 "    if (layout_dirty_)\n        return true;\n"
                 "    for (int l_ = 0; l_ <= " << g << "::kPasses; ++l_)\n"
                 "        if (dirty_.intersects(" << g << "::kLevels[l_]))\n            return true;\n";''')
