# v11 stage 4: an element whose placement is bound to something that changes
# can be the top of a recording, but not inside another one -- or every move
# would record its static parent again.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:60])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

patch('dil/compiler/dil_emit.cpp', [
    ("            if (placing)\n                continue;\n",
     "            if (placing)\n"
     "            {\n"
     "                if (!scale_only)\n"
     "                    moving.insert(s.elem);\n"
     "                continue;\n"
     "            }\n"),
    ("        std::set<const Element*> moved;   // written, animated or reached after construction\n",
     "        std::set<const Element*> moved;   // written, animated or reached after construction\n"
     "        std::set<const Element*> moving;  // placed by a binding that changes\n"),
    ("            for (const ElementPtr& ch : e.children)\n"
     "            {\n"
     "                ok = walk(*ch) && ok;\n",
     "            for (const ElementPtr& ch : e.children)\n"
     "            {\n"
     "                // A child that moves on its own is recorded on its own.\n"
     "                ok = walk(*ch) && !moving.count(ch.get()) && ok;\n"),
])
print('ok')
