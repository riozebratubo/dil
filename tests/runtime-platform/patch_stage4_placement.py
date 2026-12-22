# v11 stage 4: a binding that only places or sizes an element no longer stops
# its subtree being cached -- where things are is the recording's key -- and
# the key also holds each descendant's z, opacity, rotation and scale, which
# change the drawing without changing a frame.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:60])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

E = 'dil/compiler/dil_emit.cpp'
patch(E, [
    ("    // Whether `id` appears in `text` as a whole identifier.\n",
     "    // What only says where an element goes and how big it is -- or whether it\n"
     "    // is drawn, how transparent, turned or scaled -- all of which the runtime\n"
     "    // keys a recording on, so a binding to one of them moves the subtree\n"
     "    // without making it any less static.\n"
     "    static bool placement_prop(const std::string& n)\n"
     "    {\n"
     "        static const char* const kPlace[] = {\n"
     "            \"x\", \"y\", \"z\", \"width\", \"height\", \"implicitWidth\", \"implicitHeight\",\n"
     "            \"visible\", \"opacity\", \"rotation\", \"scale\",\n"
     "        };\n"
     "        for (const char* p : kPlace)\n"
     "            if (n == p)\n"
     "                return true;\n"
     "        return n.compare(0, 8, \"anchors.\") == 0 || n.compare(0, 7, \"Layout.\") == 0 ||\n"
     "               n.compare(0, 15, \"LayoutMirroring\") == 0;\n"
     "    }\n\n"
     "    // Whether `id` appears in `text` as a whole identifier.\n"),
    ("            for (int d : s.deps)\n"
     "                if (d < 0 || (size_t)d >= info.slots.size() || !info.slots[(size_t)d].is_scale)\n"
     "                    scale_only = false;\n",
     "            for (int d : s.deps)\n"
     "                if (d < 0 || (size_t)d >= info.slots.size() || !info.slots[(size_t)d].is_scale)\n"
     "                    scale_only = false;\n"
     "            const bool placing = s.assign && placement_prop(s.assign->name) && !s.is_scroll &&\n"
     "                                 !s.is_enabled && !s.is_poll && !s.is_bind && !s.is_motion &&\n"
     "                                 s.state_ov < 0 && s.anchor_ov < 0 && s.parent_ov < 0;\n"
     "            if (placing)\n"
     "                continue;\n"),
])

D = 'dil/runtime/dil.cpp'
patch(D, [
    ("        key.push_back(k->mirrored() ? 1.0f : 0.0f);\n        geometry_key(*k, origin, key);\n",
     "        key.push_back(k->mirrored() ? 1.0f : 0.0f);\n"
     "        key.push_back(k->z);\n"
     "        key.push_back(k->opacity);\n"
     "        key.push_back(k->rotation);\n"
     "        key.push_back(k->scale);\n"
     "        geometry_key(*k, origin, key);\n"),
    ("// The layout of everything under `it`, relative to `origin`, as the key holds\n"
     "// it: whether each is drawn at all, where, how big, and which way it reads.\n",
     "// The layout of everything under `it`, relative to `origin`, as the key holds\n"
     "// it: whether each is drawn at all, where, how big, which way it reads, and\n"
     "// how it is stacked, faded and turned -- everything a binding dilc let\n"
     "// through can change.\n"),
])
print('ok')
