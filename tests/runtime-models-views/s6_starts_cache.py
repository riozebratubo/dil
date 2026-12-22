"""v9 stage 6, from profiling the scale page: ListView::rebuild_starts() summed
all 10,000 rows' sizes on every call, several times a placement, and a list
with transitions playing is placed every frame. It now does nothing when
nothing it sums from changed: the sizes, the row count, the room before the
first row, the spacing, the estimate for unmeasured rows and the grid's shape."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/runtime/dil_view.h')
h.rep(r'''    std::vector<float> starts_;   // rows + 1 entries: where each row starts, and the end''', r'''    std::vector<float> starts_;   // rows + 1 entries: where each row starts, and the end

    // What starts_ was last summed from; sizes_changed_ is set by whatever
    // changes sizes_.
    struct StartsKey
    {
        int   rows = -1, cols = 0;
        float lead = 0.0f, spacing = 0.0f, fixed = 0.0f, est = 0.0f, cell = 0.0f;
        bool  grid = false;
        bool operator==(const StartsKey& o) const
        {
            return rows == o.rows && cols == o.cols && lead == o.lead && spacing == o.spacing &&
                   fixed == o.fixed && est == o.est && cell == o.cell && grid == o.grid;
        }
    };
    StartsKey starts_key_;
    bool      sizes_changed_ = true;''')
h.save()

c = Patch('dil/runtime/dil_view.cpp')
c.rep(r'''void ListView::set_size(int row, float px)
{
    float& s = sizes_[(size_t)row];''', r'''void ListView::set_size(int row, float px)
{
    sizes_changed_ = true;
    float& s = sizes_[(size_t)row];''')
c.rep(r'''void ListView::rebuild_starts()
{
    if (grid_)''', r'''void ListView::rebuild_starts()
{
    StartsKey key;
    key.rows    = rows;
    key.cols    = cols_;
    key.lead    = lead_;
    key.spacing = spacing;
    key.fixed   = fixed_size;
    key.est     = estimate();
    key.cell    = cell_main_;
    key.grid    = grid_;
    if (!sizes_changed_ && key == starts_key_ && starts_.size() == (size_t)rows + 1)
        return;
    sizes_changed_ = false;
    starts_key_    = key;

    if (grid_)''')
c.rep(r'''    sizes_.assign((size_t)rows, -1.0f);''', r'''    sizes_.assign((size_t)rows, -1.0f);
    sizes_changed_ = true;''')
c.rep(r'''            sizes_.insert(sizes_.begin() + op.first, (size_t)k, -1.0f);''', r'''            sizes_.insert(sizes_.begin() + op.first, (size_t)k, -1.0f);
            sizes_changed_ = true;''')
c.rep(r'''            sizes_.erase(sizes_.begin() + op.first, sizes_.begin() + op.last + 1);
            rows -= k;''', r'''            sizes_.erase(sizes_.begin() + op.first, sizes_.begin() + op.last + 1);
            sizes_changed_ = true;
            rows -= k;''')
c.rep(r'''            sizes_.erase(sizes_.begin() + op.first, sizes_.begin() + op.last + 1);
            sizes_.insert(sizes_.begin() + op.to, part.begin(), part.end());''', r'''            sizes_.erase(sizes_.begin() + op.first, sizes_.begin() + op.last + 1);
            sizes_.insert(sizes_.begin() + op.to, part.begin(), part.end());
            sizes_changed_ = true;''')
c.save()
print('ok')
