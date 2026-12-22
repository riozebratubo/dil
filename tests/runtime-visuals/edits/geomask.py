import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

N = chr(92) + 'n'

# ---- the mask itself -------------------------------------------------------
edit('dil/compiler/dil_sema.h',
'''    std::vector<uint64_t>              layout_mask;''',
'''    std::vector<uint64_t>              layout_mask;

    // The slots that read resolved geometry. Nothing in the graph can tell them
    // that a picture decoded on a worker has just made an item a different
    // size, so when one lands they are all marked dirty at once. See
    // dil::content_revision().
    std::vector<uint64_t>              geom_read_mask;''')

edit('dil/compiler/dil_sema.cpp',
'''        info.layout_mask.assign((size_t)info.words, 0ull);
        for (const Slot& s : info.slots)
            if (s.geometry)
                info.layout_mask[(size_t)(s.index >> 6)] |= 1ull << (s.index & 63);''',
'''        info.layout_mask.assign((size_t)info.words, 0ull);
        for (const Slot& s : info.slots)
            if (s.geometry)
                info.layout_mask[(size_t)(s.index >> 6)] |= 1ull << (s.index & 63);

        info.geom_read_mask.assign((size_t)info.words, 0ull);
        for (const Slot& s : info.slots)
            if (!s.geo_reads.empty() || !s.implicit_reads.empty())
                info.geom_read_mask[(size_t)(s.index >> 6)] |= 1ull << (s.index & 63);''')

# ---- emitted beside kLayoutMask --------------------------------------------
edit('dil/compiler/dil_emit.cpp',
'''             "const uint64_t kLayoutMask[" << info.words << "] = ";
        words(o, info.layout_mask);
        o << ";''' + N + N + '''";''',
'''             "const uint64_t kLayoutMask[" << info.words << "] = ";
        words(o, info.layout_mask);
        o << ";''' + N + N + '''"
             "// The bindings that read where something ended up. A picture arriving from\\n"
             "// a worker moves things without any slot having changed, so they are marked\\n"
             "// dirty together when one does.\\n"
             "const uint64_t kGeomReadMask[" << info.words << "] = ";
        words(o, info.geom_read_mask);
        o << ";''' + N + N + '''";''')

# ---- and used ---------------------------------------------------------------
edit('dil/compiler/dil_emit.cpp',
'''             "    // A picture decoded on a worker has landed, or failed to: it wants a''' + N + '''"
             "    // different size now than the one the layout was told.''' + N + '''"
             "    if (dil::content_revision() != seen_content_)''' + N + '''    {''' + N + '''"
             "        seen_content_ = dil::content_revision();''' + N + '''"
             "        need_ = true;''' + N + '''"
             "    }''' + N + '''";''',
'''             "    // A picture decoded on a worker has landed, or failed to: it wants a''' + N + '''"
             "    // different size now than the one the layout was told, and whatever reads''' + N + '''"
             "    // where things ended up has to look again.''' + N + '''"
             "    if (dil::content_revision() != seen_content_)''' + N + '''    {''' + N + '''"
             "        seen_content_ = dil::content_revision();''' + N + '''"
             "        dirty_.or_mask(" << g << "::kGeomReadMask);''' + N + '''"
             "        need_ = true;''' + N + '''"
             "    }''' + N + '''";''')

print('ok')
