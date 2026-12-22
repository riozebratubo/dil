"""v9 stage 3, B1 fixes: a container's created children in the order the
container holds them, and generated locals that a property named rows or made
would shadow."""
import re
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

c = Patch('dil/runtime/dil_created.cpp')
c.rep(r'''void Created::children(const Item* container, std::vector<HandleRef>& out) const
{
    out.clear();
    for (const Entry& e : items_)
        if (e.container == container && !e.dying)
            out.push_back(e.inst->dil_handle_());
}''', r'''// In the order the container holds them, which an index given to create() or
// a move decides, not the order they were made in.
void Created::children(const Item* container, std::vector<HandleRef>& out) const
{
    out.clear();
    const std::vector<Item*>* kids = container ? container->child_list() : nullptr;
    if (!kids)
        return;
    for (const Item* k : *kids)
        for (const Entry& e : items_)
            if (e.container == container && !e.dying && &e.inst->dil_item_() == k)
            {
                out.push_back(e.inst->dil_handle_());
                break;
            }
}''')
c.save()

p = 'dil/compiler/dil_emit.cpp'
lines = open(p, encoding='utf-8').read().split('\n')
for n in (1364, 1447, 4129, 4167, 4174, 4177):
    lines[n - 1] = re.sub(r'\brows_\b', 'dil_rows_', lines[n - 1])
for n in (4137, 4153, 4179, 4181, 4205, 4206, 4227):
    lines[n - 1] = re.sub(r'\bmade_\b', 'dil_made_', lines[n - 1])
open(p, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines))
print('ok')
