# v11 stage 4: Item::paint_cache and the per-subtree recording it keeps.
p='dil/runtime/dil.h'
s=open(p,encoding='utf-8').read()
old="    AccessibleAttached* accessible = nullptr;\n"
assert s.count(old)==1
s=s.replace(old, old+'''
    // v11 stage 4: set by dilc on the top of a subtree it found static -- no
    // binding, state, animation, handler, picture or layer anywhere inside,
    // so nothing in it can change what is drawn except where layout puts it.
    // What the subtree paints is then recorded once and drawn again from the
    // recording while its layout, the scale, the opacity it is drawn at and
    // the fonts stay the same. See dil_paint_cache.cpp.
    PaintCache* paint_cache = nullptr;
''',1)
old="class Item;\n"
assert s.count(old)>=1
s=s.replace(old, old+'''
// v11 stage 4: what a static subtree painted, and what it was painted under.
// A member of the generated component beside the item it belongs to, so a
// screen dilc found nothing static in carries none.
struct PaintCache
{
    DrawRecording      rec;
    std::vector<float> key;
    bool               valid    = false;
    bool               disabled = false;   // painted something a recording cannot carry
};

// Drops every recording, for whatever writes an item's fields from outside the
// component -- the preview's inspector. Recorded again the next time each is
// drawn.
void invalidate_paint_caches();

// Counted since the process started: subtrees drawn from a recording, and
// recordings made. What the tests and the inspector read.
struct PaintCacheCounters
{
    unsigned long long replayed = 0;
    unsigned long long recorded = 0;
};
PaintCacheCounters paint_cache_counters();
''',1)
old="    void render(const Ctx& c);\n"
assert s.count(old)==1
s=s.replace(old, old+'''
private:
    void paint_through_cache(const Ctx& c);   // dil_paint_cache.cpp

public:
''',1)
open(p,'w',encoding='utf-8').write(s)

p='dil/runtime/dil.cpp'
s=open(p,encoding='utf-8').read()
old="""    if (turn)
        c.dl->push_transform(local_transform());

    paint(c);
"""
assert s.count(old)==1
s=s.replace(old,"""    if (turn)
        c.dl->push_transform(local_transform());

    if (paint_cache && c.dl && !layered)
        paint_through_cache(c);
    else
        paint(c);
""",1)
open(p,'w',encoding='utf-8').write(s)
