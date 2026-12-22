# One-off edit (2026-10-20): native fast animations -- what one moves is
# named by a callback at each full frame, and another moves them after each
# fast-frame step (StackView's slide, dil_nav.cpp). Field 8: a translation.
# Run once from the repo root.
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


edit('dil/runtime/dil_animation.h', [
    ('''    void set_fast(Item* const* items, int count, uint8_t fields);''',
     '''    void set_fast(Item* const* items, int count, uint8_t fields);

    // A native one (StackView's slide, dil_nav.cpp): what it moves is decided
    // as it runs. `targets` names them at the top of each full frame (none:
    // no fast frames now), and `apply` runs after each fast-frame step to move
    // them, telling dil::fast_touch() which. Field 8 is a translation: the
    // targets' x and y, written without a layout pass.
    void set_fast_native(void (*targets)(void* ctx, std::vector<Item*>& out), void (*apply)(void* ctx),
                         void* ctx, uint8_t fields);
    bool fast_native() const { return fast_targets_ != nullptr; }
    void refresh_fast_items()
    {
        if (fast_targets_)
        {
            fast_items_.clear();
            fast_targets_(fast_ctx_, fast_items_);
        }
    }
    void fast_apply()
    {
        if (fast_apply_)
            fast_apply_(fast_ctx_);
    }'''),
    ('''    std::vector<Item*> fast_items_;''',
     '''    std::vector<Item*> fast_items_;
    void (*fast_targets_)(void*, std::vector<Item*>&) = nullptr;
    void (*fast_apply_)(void*)                        = nullptr;
    void* fast_ctx_                                   = nullptr;'''),
])

edit('dil/runtime/dil_animation.cpp', [(
    '''bool Animation::fast_steppable(float ms) const''',
    '''void Animation::set_fast_native(void (*targets)(void*, std::vector<Item*>&), void (*apply)(void*), void* ctx,
                                uint8_t fields)
{
    fast_targets_ = targets;
    fast_apply_   = apply;
    fast_ctx_     = ctx;
    set_fast(nullptr, 0, fields);
}

bool Animation::fast_steppable(float ms) const''')])
print('done')
