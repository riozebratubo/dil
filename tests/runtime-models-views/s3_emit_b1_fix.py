"""v9 stage 3, B1 fix: the emitter reaches sema's container test through an
exported name (sema's own is file-local)."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/compiler/dil_sema.h')
h.rep(r'''// Whether an element of this kind holds children.
bool is_container(const std::string& kind);''', r'''// Whether an element of this kind holds children.
bool holds_children(const std::string& kind);''')
h.save()

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''} // namespace

const char* runtime_class(const std::string& kind)
{''', r'''} // namespace

bool holds_children(const std::string& kind)
{
    return is_container(kind);
}

const char* runtime_class(const std::string& kind)
{''')
s.save()

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''el->kind == "Loader" || !is_container(el->kind))''', r'''el->kind == "Loader" || !holds_children(el->kind))''')
e.save()
print('ok')
