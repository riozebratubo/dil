# One-off edit (2026-10-20): dil.cpp's fast frames call an animation's tick,
# fast_steppable and fast_rest_ms through a table dil_animation.cpp hands over
# when it registers one, so a program that links dil.cpp without the
# animation elements (tests/runtime-layout layout-dtest) still links. Run once.
import sys


def edit(p, pairs):
    s = open(p, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for old, new in pairs:
        old = old.replace('\n', nl)
        new = new.replace('\n', nl)
        if s.count(old) != 1:
            sys.exit('%s: expected one of: %s' % (p, old[:80]))
        s = s.replace(old, new)
    open(p, 'w', encoding='utf-8', newline='').write(s)


edit('dil/runtime/dil_animation.h', [(
    '''// Fast frames (dil_fast.h): what dil_fast.cpp keeps of the animations that
// may run in one.
void fast_register(Animation* a);''',
    '''// Fast frames ("Fast frames" in dil.h): what dil.cpp keeps of the
// animations that may run in one, and how it steps them -- a table of this
// file's functions, so a program linking dil.cpp without the animation
// elements needs none of them.
struct FastAnimOps
{
    bool (*tick)(Animation* a, float dt);
    bool (*steppable)(const Animation* a, float ms);
    float (*rest_ms)(const Animation* a);
};
void fast_register(Animation* a, const FastAnimOps* ops);''')])

edit('dil/runtime/dil_animation.cpp', [(
    '''    if (!fast_)
    {
        fast_ = true;
        fast_register(this);
    }''',
    '''    static const FastAnimOps kOps = {
        [](Animation* a, float dt) { return a->tick(dt, true); },
        [](const Animation* a, float ms) { return a->fast_steppable(ms); },
        [](const Animation* a) { return a->fast_rest_ms(); },
    };
    if (!fast_)
    {
        fast_ = true;
        fast_register(this, &kOps);
    }''')])

edit('dil/runtime/dil.cpp', [
    ('''    std::vector<Animation*>         anims;     // every fast animation alive''',
     '''    std::vector<Animation*>         anims;     // every fast animation alive
    const FastAnimOps*              ops = nullptr;   // how to step them (dil_animation.cpp)'''),
    ('''void fast_register(Animation* a) { fast_state().anims.push_back(a); }''',
     '''void fast_register(Animation* a, const FastAnimOps* ops)
{
    fast_state().anims.push_back(a);
    fast_state().ops = ops;
}'''),
    ('''    if (!s.enabled || !s.ready || draw_list().serial() != s.serial)
        return fast_refuse();''',
     '''    if (!s.enabled || !s.ready || !s.ops || draw_list().serial() != s.serial)
        return fast_refuse();'''),
    ('''        if (!a->fast_steppable(ms))
            return fast_refuse();''',
     '''        if (!s.ops->steppable(a, ms))
            return fast_refuse();'''),
    ('''        if (a->running() && !a->paused())
            a->tick(dt, true);''',
     '''        if (a->running() && !a->paused())
            s.ops->tick(a, dt);'''),
    ('''                const float rest = a->fast_rest_ms();''',
     '''                const float rest = s.ops->rest_ms(a);'''),
])

for p in ('tests/runtime-anim-states/anim_elements_dtest.cpp', 'tests/runtime-anim-states/anim-elements-test.cpp'):
    edit(p, [('''void fast_register(Animation*) {}''', '''void fast_register(Animation*, const FastAnimOps*) {}''')])
print('done')
