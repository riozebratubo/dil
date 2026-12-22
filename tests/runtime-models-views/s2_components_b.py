import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''    void expand_components(Element& root, int depth)
    {
        std::map<std::string, Element*> comps;
        collect_components(root, comps);''', r'''    void expand_components(Element& root, int depth,
                           const std::map<std::string, Element*>* around = nullptr)
    {
        std::map<std::string, Element*> comps;
        if (around)
            comps = *around;   // a copy can use a Component written outside it
        collect_components(root, comps);''')
p.rep(r'''                expand_components(*copy, depth + 1);''', r'''                expand_components(*copy, depth + 1, &comps);''')
p.save()
print('ok')
