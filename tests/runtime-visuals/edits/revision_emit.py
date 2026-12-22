import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

N = chr(92) + 'n'   # the two characters a backslash-n is in the C++ source

edit('dil/compiler/dil_emit.cpp',
'''            o << "''' + N + '''        dil::Bits<" << info.words << "> dirty_;''' + N + '''"
                 "        bool            layout_dirty_ = true;''' + N + '''"
                 "        const dil::Ctx* ctx_          = nullptr;''' + N + '''";''',
'''            o << "''' + N + '''        dil::Bits<" << info.words << "> dirty_;''' + N + '''"
                 "        bool            layout_dirty_ = true;''' + N + '''"
                 "        unsigned        seen_content_ = 0;''' + N + '''"
                 "        const dil::Ctx* ctx_          = nullptr;''' + N + '''";''')

edit('dil/compiler/dil_emit.cpp',
'''        o << "''' + N + '''    dil::Bits<" << info.words << "> dirty_;''' + N + '''"
             "    bool            layout_dirty_ = true;''' + N + '''"
             "    float           last_scale_   = 0.0f;''' + N + '''"''',
'''        o << "''' + N + '''    dil::Bits<" << info.words << "> dirty_;''' + N + '''"
             "    bool            layout_dirty_ = true;''' + N + '''"
             "    unsigned        seen_content_ = 0;''' + N + '''"
             "    float           last_scale_   = 0.0f;''' + N + '''"''')

edit('dil/compiler/dil_emit.cpp',
'''             "    bool need_ = layout_dirty_;''' + N + '''"
             "    layout_dirty_ = false;   // reported to whoever owns the layout''' + N + '''";''',
'''             "    bool need_ = layout_dirty_;''' + N + '''"
             "    layout_dirty_ = false;   // reported to whoever owns the layout''' + N + '''"
             "    // A picture decoded on a worker has landed, or failed to: it wants a''' + N + '''"
             "    // different size now than the one the layout was told.''' + N + '''"
             "    if (dil::content_revision() != seen_content_)''' + N + '''    {''' + N + '''"
             "        seen_content_ = dil::content_revision();''' + N + '''"
             "        need_ = true;''' + N + '''"
             "    }''' + N + '''";''')

print('ok')
