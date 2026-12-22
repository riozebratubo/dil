import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('dil/runtime/dil.h',
'''void set_frame_time(float dt, double time);''',
'''void set_frame_time(float dt, double time);

// Bumped when something outside the reactive graph changes how big an item
// wants to be: a picture that was being decoded on a worker arriving, or one
// that turned out not to decode at all. No binding named it, so no binding can
// depend on it -- a screen watches the number itself and lays out again when it
// moves. See dil_flush_() in the generated code.
unsigned content_revision();
void     bump_content_revision();''')

edit('dil/runtime/dil.cpp',
'''void set_frame_time(float dt, double time) { fstate().dt = dt; fstate().time = time; }''',
'''void set_frame_time(float dt, double time) { fstate().dt = dt; fstate().time = time; }

static unsigned g_content_revision = 0;

unsigned content_revision()      { return g_content_revision; }
void     bump_content_revision() { ++g_content_revision; }''')

edit('dil/runtime/dil_image.cpp',
'''    t->taken = true;
    if (!t->pending_error.empty() || (t->pending_w <= 0 && t->pending_frames.empty()))
    {
        fail(t, "%s: %s", t->key.c_str(),
             t->pending_error.empty() ? "nothing came of it" : t->pending_error.c_str());
        return;
    }''',
'''    t->taken = true;

    // Either way the item's natural size has just changed from the nothing it
    // was while the worker ran, and what was laid out around it is stale.
    bump_content_revision();

    if (!t->pending_error.empty() || (t->pending_w <= 0 && t->pending_frames.empty()))
    {
        fail(t, "%s: %s", t->key.c_str(),
             t->pending_error.empty() ? "nothing came of it" : t->pending_error.c_str());
        return;
    }''')

edit('dil/compiler/dil_emit.cpp',
'''            o << "\n        dil::Bits<" << info.words << "> dirty_;\n"
                 "        bool            layout_dirty_ = true;\n"
                 "        const dil::Ctx* ctx_          = nullptr;\n";''',
'''            o << "\n        dil::Bits<" << info.words << "> dirty_;\n"
                 "        bool            layout_dirty_ = true;\n"
                 "        unsigned        seen_content_ = 0;\n"
                 "        const dil::Ctx* ctx_          = nullptr;\n";''')

edit('dil/compiler/dil_emit.cpp',
'''        o << "\n    dil::Bits<" << info.words << "> dirty_;\n"
             "    bool            layout_dirty_ = true;\n"
             "    float           last_scale_   = 0.0f;\n"''',
'''        o << "\n    dil::Bits<" << info.words << "> dirty_;\n"
             "    bool            layout_dirty_ = true;\n"
             "    unsigned        seen_content_ = 0;\n"
             "    float           last_scale_   = 0.0f;\n"''')

edit('dil/compiler/dil_emit.cpp',
'''             "    bool need_ = layout_dirty_;\n"
             "    layout_dirty_ = false;   // reported to whoever owns the layout\n";''',
'''             "    bool need_ = layout_dirty_;\n"
             "    layout_dirty_ = false;   // reported to whoever owns the layout\n"
             "    // A picture decoded on a worker has landed, or failed to: it wants a\n"
             "    // different size now than the one the layout was told.\n"
             "    if (dil::content_revision() != seen_content_)\n    {\n"
             "        seen_content_ = dil::content_revision();\n"
             "        need_ = true;\n"
             "    }\n";''')

print('ok')
