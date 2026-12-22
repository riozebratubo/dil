import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

N = chr(92) + 'n'

# A delegate reports `need_` to the component holding it, and that one already
# watches the revision -- so the delegate has no use for a copy of its own.
edit('dil/compiler/dil_emit.cpp',
'''                 "        bool            layout_dirty_ = true;''' + N + '''"
                 "        unsigned        seen_content_ = 0;''' + N + '''"
                 "        const dil::Ctx* ctx_          = nullptr;''' + N + '''";''',
'''                 "        bool            layout_dirty_ = true;''' + N + '''"
                 "        const dil::Ctx* ctx_          = nullptr;''' + N + '''";''')

print('ok')
