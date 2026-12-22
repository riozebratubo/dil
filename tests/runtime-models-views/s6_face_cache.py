"""v9 stage 6, from profiling the scale page: every Text looked its face up in
the font registry -- string compares over every registered face -- each time it
was measured or painted. The registry now counts its changes, and a Text keeps
the face it was given for its family, weight and slant until the registry
changes."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/render/dil_font.h')
h.rep(r'''void register_face(const char* family, int weight, bool italic, Face* f);''', r'''void register_face(const char* family, int weight, bool italic, Face* f);

// Bumped by anything that can change what select() answers: a default, a
// registration, a resolver, and what a resolver was asked. A caller that keeps
// an answer compares this.
uint32_t generation();''')
h.save()

c = Patch('dil/render/dil_font.cpp')
c.rep(r'''    Resolver                resolver = nullptr;''', r'''    Resolver                resolver = nullptr;
    uint32_t                generation = 0;''')
c.rep(r'''void register_face(const char* family, int weight, bool italic, Face* f)
{''', r'''uint32_t generation() { return st().generation; }

void register_face(const char* family, int weight, bool italic, Face* f)
{
    ++st().generation;''')
c.rep(r'''            r.face   = found;
            s.registry.push_back(r);''', r'''            r.face   = found;
            s.registry.push_back(r);
            ++s.generation;   // the family is known now, which changes other answers''')
c.rep(r'''void set_resolver(Resolver r) { st().resolver = r; }

void set_default_family(const char* family)
{
    st().def_family = family ? family : "";
}''', r'''void set_resolver(Resolver r)
{
    st().resolver = r;
    ++st().generation;
}

void set_default_family(const char* family)
{
    st().def_family = family ? family : "";
    ++st().generation;
}''')
c.rep(r'''void set_default(Face* f, float px)
{''', r'''void set_default(Face* f, float px)
{
    ++st().generation;''')
c.save()

d = Patch('dil/runtime/dil.h')
d.rep(r'''    const font::Layout& laid(int slot, const font::Style& s, const std::string& body_, float wrap_w,
                             font::Wrap w, font::Elide e) const;''', r'''    const font::Layout& laid(int slot, const font::Style& s, const std::string& body_, float wrap_w,
                             font::Wrap w, font::Elide e) const;

    // The face select() gave for font_family, the weight and the slant, until
    // any of those or the registry changes (v9 stage 6).
    mutable font::Selected sel_;
    mutable std::string    sel_family_;
    mutable int            sel_weight_  = -1;
    mutable bool           sel_italic_  = false;
    mutable uint32_t       sel_gen_     = 0;
    mutable bool           sel_valid_   = false;''')
d.save()

r = Patch('dil/runtime/dil.cpp')
r.rep(r'''font::Style Text::style(float scale) const
{
    const font::Selected sel =
        font::select(font_family.empty() ? nullptr : font_family.c_str(),
                     font_bold ? font::WeightBold : font_weight, font_italic);''', r'''font::Style Text::style(float scale) const
{
    const int weight = font_bold ? font::WeightBold : font_weight;
    if (!sel_valid_ || sel_gen_ != font::generation() || sel_weight_ != weight || sel_italic_ != font_italic ||
        sel_family_ != font_family)
    {
        sel_        = font::select(font_family.empty() ? nullptr : font_family.c_str(), weight, font_italic);
        sel_family_ = font_family;
        sel_weight_ = weight;
        sel_italic_ = font_italic;
        sel_gen_    = font::generation();
        sel_valid_  = true;
    }
    const font::Selected& sel = sel_;''')
r.save()
print('ok')
