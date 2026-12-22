# v11 stage 4: a switch that turns paint caching off (for comparing against),
# the preview's --no-paint-cache, and the inspector dropping recordings when it
# writes an element's field from outside.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:60])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

patch('dil/preview/dil_preview.cpp', [
    ("            fld.set(it, parse_value(fld.type, value, fld.get ? fld.get(it) : dil::Value()));\n",
     "            fld.set(it, parse_value(fld.type, value, fld.get ? fld.get(it) : dil::Value()));\n"
     "            dil::invalidate_paint_caches();   // written from outside: no recording knows\n"),
    ('        else if (a == "--no-panel")  g.panel     = false;\n',
     '        else if (a == "--no-panel")  g.panel     = false;\n'
     '        else if (a == "--no-paint-cache") dil::set_paint_caching(false);\n'),
    ('        "  --no-panel             hide the side panel\\n"\n',
     '        "  --no-panel             hide the side panel\\n"\n'
     '        "  --no-paint-cache       paint static subtrees every frame instead of replaying\\n"\n'),
])
patch('dil/runtime/dil.h', [
    ("PaintCacheCounters paint_cache_counters();\n",
     "PaintCacheCounters paint_cache_counters();\n\n"
     "// Off paints every static subtree the ordinary way, every frame: what a test\n"
     "// compares the recordings against. On by default.\n"
     "void set_paint_caching(bool on);\n"),
])
patch('dil/runtime/dil.cpp', [
    ("void invalidate_paint_caches() { ++g_epoch; }\n",
     "bool g_caching = true;\n\nvoid invalidate_paint_caches() { ++g_epoch; }\n\n"
     "void set_paint_caching(bool on) { g_caching = on; }\n"),
    ("    if (pc.disabled || !dl.transform_translation_only())\n",
     "    if (!g_caching || pc.disabled || !dl.transform_translation_only())\n"),
])
print('ok')
