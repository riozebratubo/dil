# v11 stage 4: DrawList reserved exactly what each primitive needed, which
# defeats std::vector's doubling -- every glyph copied the whole vertex buffer,
# so a frame's first build was quadratic in its vertex count. Found as the ~15 s
# the preview took to show MainScreen (its panel lists 1578 slots).

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:60])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

patch('dil/render/dil_draw.cpp', [
    ("void DrawList::prim_reserve(size_t idx_count, size_t vtx_count)\n{\n"
     "    idx_.reserve(idx_.size() + idx_count);\n"
     "    vtx_.reserve(vtx_.size() + vtx_count);\n}\n",
     "void DrawList::prim_reserve(size_t idx_count, size_t vtx_count)\n{\n"
     "    reserve_more(idx_, idx_count);\n"
     "    reserve_more(vtx_, vtx_count);\n}\n"),
    ("    vtx_.reserve(vtx_.size() + r.vtx.size());\n",
     "    reserve_more(vtx_, r.vtx.size());\n"),
    ("            idx_.reserve(idx_.size() + run.count);\n",
     "            reserve_more(idx_, run.count);\n"),
    ("    path_.reserve(path_.size() + (size_t)segments + 1);\n",
     "    reserve_more(path_, (size_t)segments + 1);\n"),
    # the helper, ahead of everything that uses it
    ("namespace {\n\n// The clip a recording is painted under: nothing a screen draws reaches it.\n",
     "namespace {\n\n// The clip a recording is painted under: nothing a screen draws reaches it.\n"),
])

s = open('dil/render/dil_draw.cpp', encoding='utf-8').read()
marker = '#include <math.h>\n'
assert s.count(marker) == 1
helper = '''
namespace dil {
namespace {

// Room for `more` on top of what is there, growing by at least half again: a
// reserve of exactly what one primitive needs would copy the whole buffer on
// every primitive, which made a frame's first build quadratic in its vertices.
template <class T>
void reserve_more(std::vector<T>& v, size_t more)
{
    const size_t want = v.size() + more;
    if (want <= v.capacity())
        return;
    const size_t grown = v.capacity() + v.capacity() / 2;
    v.reserve(want > grown ? want : grown);
}

} // namespace
} // namespace dil
'''
s = s.replace(marker, marker + helper, 1)
open('dil/render/dil_draw.cpp', 'w', encoding='utf-8').write(s)
print('ok')
