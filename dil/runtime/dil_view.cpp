// DIL - ListView. See dil_view.h.

#include "dil/runtime/dil_view.h"
#include "dil/runtime/dil_trace.h"
#include "dil/runtime/dil_fling.h"
#if defined(DIL_HOOKS)
#include "dil/runtime/dil_reflect.h"   // counters(): what a placement cost
#endif

#include <algorithm>
#include <cmath>

namespace dil {

namespace {

// However small a delegate measures, a row counts as this many px when working
// out how many rows fill the viewport: an empty delegate cannot make a view
// create every row it has.
const float kMinRow = 1.0f;

// And a placement never makes more copies than this, whatever it works out.
const int kMaxLive = 4096;

} // namespace

ListView::ListView()
{
    flickable_direction = Direction::Auto;
}

ListView::~ListView() = default;

//-----------------------------------------------------------------------------
// Rows and their sizes
//-----------------------------------------------------------------------------

float ListView::estimate() const
{
    if (fixed_size >= 0.0f)
        return fixed_size;
    if (known_n_ > 0)
        return (float)(known_sum_ / (double)known_n_);
    return 0.0f;
}

void ListView::set_size(int row, float px)
{
    sizes_changed_ = true;
    float& s = sizes_[(size_t)row];
    double dsum = 0.0;
    int    dn   = 0;
    if (s >= 0.0f)
    {
        known_sum_ -= s;
        --known_n_;
        dsum -= s;
        --dn;
    }
    s = px;
    if (px >= 0.0f)
    {
        known_sum_ += px;
        ++known_n_;
        dsum += px;
        ++dn;
    }
    if (fw_valid_ && (dsum != 0.0 || dn != 0))
        fw_add(row, dsum, dn);
}

//-----------------------------------------------------------------------------
// A list's starts (review 2026-11-22b #4)
//-----------------------------------------------------------------------------

void ListView::fw_build() const
{
    const size_t n = sizes_.size();
    fw_sum_.assign(n + 1, 0.0);
    fw_n_.assign(n + 1, 0);
    for (size_t i = 1; i <= n; ++i)
    {
        const float s = sizes_[i - 1];
        if (s >= 0.0f)
        {
            fw_sum_[i] += s;
            fw_n_[i] += 1;
        }
        const size_t up = i + (i & (~i + 1));
        if (up <= n)
        {
            fw_sum_[up] += fw_sum_[i];
            fw_n_[up] += fw_n_[i];
        }
    }
    fw_valid_ = true;
}

void ListView::fw_add(int row, double sum, int n)
{
    const size_t size = fw_sum_.size();
    for (size_t i = (size_t)row + 1; i < size; i += i & (~i + 1))
    {
        fw_sum_[i] += sum;
        fw_n_[i] += n;
    }
}

void ListView::fw_prefix(int r, double& sum, int& n) const
{
    if (!fw_valid_ || fw_sum_.size() != sizes_.size() + 1)
        fw_build();
    sum = 0.0;
    n   = 0;
    for (size_t i = (size_t)std::min(r, (int)sizes_.size()); i > 0; i -= i & (~i + 1))
    {
        sum += fw_sum_[i];
        n += fw_n_[i];
    }
}

int ListView::start_bound(float v, bool upper) const
{
    if (!list_starts())
    {
        const int n = std::min(rows, (int)starts_.size());
        const auto it = upper ? std::upper_bound(starts_.begin(), starts_.begin() + n, v)
                              : std::lower_bound(starts_.begin(), starts_.begin() + n, v);
        return (int)(it - starts_.begin());
    }
    int lo = 0, hi = rows;
    while (lo < hi)
    {
        const int   mid = lo + (hi - lo) / 2;
        const float s   = row_start(mid);
        if (upper ? s <= v : s < v)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

float ListView::cross_of(int row) const
{
    if (masonry_)
    {
        if (row < 0 || (size_t)row >= col_of_.size())
            return 0.0f;
        // Right to left (mirrored, or layoutDirection), the placement is
        // turned over as a whole (turned()): the first column ends up at the
        // right, and a grid narrower than the view against its right edge,
        // as written.
        return (float)col_of_[(size_t)row] * (cell_cross_ + cross_gap_);
    }
    if (!grid_ || cols_ <= 0)
        return 0.0f;
    return (float)(row % cols_) * cell_cross_;
}

void ListView::rebuild_starts()
{
    // A list's starts are worked out when asked, from the trees set_size()
    // keeps (row_start): nothing is summed here.
    if (list_starts())
    {
        if (!starts_.empty())
            starts_.clear();
        starts_key_    = StartsKey{};
        sizes_changed_ = false;
        if (tree_starts() && (!fw_valid_ || fw_sum_.size() != sizes_.size() + 1))
            fw_build();
        return;
    }
    StartsKey key;
    key.rows    = rows;
    key.cols    = cols_;
    key.lead    = lead_;
    key.spacing = spacing;
    key.fixed   = fixed_size;
    key.est     = estimate();
    key.cell    = cell_main_;
    key.grid    = grid_;
    key.masonry = masonry_;
    if (!sizes_changed_ && key == starts_key_ && starts_.size() == (size_t)rows + 1)
        return;
    sizes_changed_ = false;
    starts_key_    = key;

    if (masonry_)
    {
        // Each row under the column that is shortest when its turn comes --
        // the leftmost of equals -- so starts_ never goes down.
        const int          n   = cols_ > 0 ? cols_ : 1;
        const float        est = estimate();
        std::vector<float> ends((size_t)n, lead_);
        starts_.resize((size_t)rows + 1);
        col_of_.assign((size_t)rows, 0);
        float tallest = 0.0f;
        for (int r = 0; r < rows; ++r)
        {
            int best = 0;
            for (int k = 1; k < n; ++k)
                if (ends[(size_t)k] < ends[(size_t)best])
                    best = k;
            starts_[(size_t)r] = ends[(size_t)best];
            col_of_[(size_t)r] = best;
            const float sz = sizes_[(size_t)r] >= 0.0f ? sizes_[(size_t)r] : est;
            ends[(size_t)best] += sz + spacing;
            tallest = std::max(tallest, sz);
        }
        const float end = *std::max_element(ends.begin(), ends.end());
        starts_[(size_t)rows] = rows > 0 ? end - spacing : lead_;
        tallest_ = tallest;
        return;
    }
    if (grid_)
    {
        // A line of cells starts where the line does.
        const int n = cols_ > 0 ? cols_ : 1;
        starts_.resize((size_t)rows + 1);
        for (int r = 0; r < rows; ++r)
            starts_[(size_t)r] = lead_ + (float)(r / n) * cell_main_;
        starts_[(size_t)rows] = lead_ + (float)(rows > 0 ? (rows - 1) / n + 1 : 0) * cell_main_;
        return;
    }
}

float ListView::content_end() const
{
    if (!list_starts() && starts_.empty())
        return lead_ + tail_;
    return row_start(rows) + tail_;
}

// The last row starting before `end`: the last one any of [.., end) shows.
int ListView::row_before(float end) const
{
    if (rows <= 0 || end <= 0.0f)
        return 0;
    const int r = start_bound(end, false) - 1;
    return r < 0 ? 0 : (r >= rows ? rows - 1 : r);
}

int ListView::row_at(float pos) const
{
    if (rows <= 0)
        return 0;
    if (pos <= 0.0f)
        return 0;
    // The last row starting at or before `pos`.
    const int r = start_bound(pos, true) - 1;
    return r < 0 ? 0 : (r >= rows ? rows - 1 : r);
}

// The row (0-based) that is the k-th (k >= 1) measured one, or the k-th not
// measured yet: down the Fenwick tree, as its standard k-th search.
static int fw_kth(const std::vector<int>& fw_n, int k, bool measured)
{
    const int n    = (int)fw_n.size() - 1;
    int       step = 1;
    while (step * 2 <= n)
        step *= 2;
    int pos = 0;
    for (; step > 0; step /= 2)
    {
        const int next = pos + step;
        if (next > n)
            continue;
        const int here = measured ? fw_n[(size_t)next] : (next & -next) - fw_n[(size_t)next];
        if (here < k)
        {
            pos = next;
            k -= here;
        }
    }
    return pos;
}

// Where a list's row starts, rows (the end) included. Not one fixed size:
// lead + the measured sizes before it + the average for each row before it
// not measured yet + the spacing. A run of measured rows after rows that are
// only counted starts on a whole pixel, and the rows after it in the run (and
// the counted ones that follow it) keep that run's shift: the average is a
// fraction (31.37), and a view taken straight to a far row
// (positionViewAtIndex, positionViewAtEnd) drew every row there that fraction
// of a pixel off -- soft edges and text until something scrolled it back. The
// average itself stays exact, so the content's length is as good an estimate
// as before. Each run keeps its own shift, where the old sum carried every
// earlier one along; only rows no one has measured, and so never drawn, can
// tell the difference.
float ListView::row_start(int row) const
{
    if (row < 0 || row > rows)
        return 0.0f;
    if (!list_starts())
        return (size_t)row < starts_.size() ? starts_[(size_t)row] : 0.0f;
    if (rows <= 0)
        return lead_;
    if (fixed_size >= 0.0f)
    {
        const float at = lead_ + (float)row * (fixed_size + spacing);
        return row == rows ? at - spacing : at;
    }
    const double est = (double)estimate();
    auto raw = [&](int r, int& unknown) {
        double sum = 0.0;
        int    n   = 0;
        fw_prefix(r, sum, n);
        unknown = r - n;
        return (double)lead_ + sum + est * (double)unknown + (double)r * (double)spacing;
    };
    int          unknown = 0;
    const double at      = raw(row, unknown);
    double       shift   = 0.0;
    if (unknown > 0)
    {
        // The run's first measured row: just after the last row before it
        // that is only counted.
        const int known_before = row - unknown;
        int       first        = -1;
        if (row < rows && sizes_[(size_t)row] >= 0.0f)
            first = fw_kth(fw_n_, unknown, false) + 1;
        else if (known_before > 0)
        {
            const int last = fw_kth(fw_n_, known_before, true);   // the last measured row before it
            const int up   = last - (known_before - 1);           // counted rows before that one
            if (up > 0)
                first = fw_kth(fw_n_, up, false) + 1;
        }
        if (first >= 0)
        {
            int          u = 0;
            const double b = raw(first, u);
            shift          = (double)std::round((float)b) - b;
        }
    }
    const double out = at + shift;
    return (float)(row == rows ? out - (double)spacing : out);
}

float ListView::row_size(int row) const
{
    if (row < 0 || row >= rows)
        return 0.0f;
    if (fixed_size >= 0.0f)
        return fixed_size;
    const float s = sizes_[(size_t)row];
    return s >= 0.0f ? s : estimate();
}

float ListView::axis_pos() const
{
    return across() ? h_.pos : v_.pos;
}

void ListView::set_axis_pos(float px)
{
    (across() ? h_ : v_).pos = px;
}

//-----------------------------------------------------------------------------
// Copies
//-----------------------------------------------------------------------------

int ListView::live_index(int row) const
{
    const auto it = std::lower_bound(live_.begin(), live_.end(), row,
                                     [](const Live& l, int r) { return l.row < r; });
    return (it != live_.end() && it->row == row) ? (int)(it - live_.begin()) : -1;
}

void* ListView::obtain(int row, const Ctx& c)
{
    void* copy = nullptr;
    if (!pool_.empty() && delegate.reused)
    {
        copy = pool_.back();
        pool_.pop_back();
        // Its controls take the new row's look at once (AnimSnapScope): a
        // Switch slid from the old row's value as if it had been toggled.
        AnimSnapScope snap;
        delegate.reused(delegate.scope, copy, row, &c);
    }
    else if (delegate.make)
    {
        copy = delegate.make(delegate.scope, row, &c);
    }
    if (!copy)
        return nullptr;
    Live l;
    l.row  = row;
    l.copy = copy;
    const auto at = std::lower_bound(live_.begin(), live_.end(), row,
                                     [](const Live& a, int r) { return a.row < r; });
    live_.insert(at, l);
    return copy;
}

void ListView::release(size_t at, bool may_pool)
{
    void* copy = live_[at].copy;
    live_.erase(live_.begin() + (long)at);
    if (delegate.item)
    {
        const Item* it = delegate.item(copy);
        for (size_t i = children.size(); i-- > 0;)
            if (children[i] == it)
            {
                repaint(this);   // a delegate let go (P1)
                children.erase(children.begin() + (long)i);
            }
    }
    if (may_pool && reuse_items && delegate.pooled && delegate.reused)
    {
        delegate.pooled(delegate.scope, copy);
        pool_.push_back(copy);
    }
    else if (delegate.drop)
    {
        delegate.drop(delegate.scope, copy);
    }
}

void ListView::release_all()
{
    while (!live_.empty())
        release(live_.size() - 1, true);
}

//-----------------------------------------------------------------------------
// Transitions
//-----------------------------------------------------------------------------

float ListView::content_pos(int row) const
{
    if (row < 0 || row > rows)
        return 0.0f;
    float at = row_start(row);
    const int hi = head_index(row);
    if (hi >= 0)
        at += heads_[(size_t)hi].size;
    return at;
}

// Before a change moves rows: where each copy is, and which run it is due if
// its place changes. Rows inserted are remembered, to play `add` once they
// have copies.
void ListView::note_positions(const ModelOp& op)
{
    // (the added rows are noted here for ListView.onAdd too, whether or not a transition is
    // written: with only onAdd it never ran until 2026-12-08, found porting views to rdil)
    if (!transitions && !delegate.added)
        return;
    auto remap = [&](int r) {
        const int k = op.last - op.first + 1;
        switch (op.kind)
        {
        case ModelOp::Insert: return r >= op.first ? r + k : r;
        case ModelOp::Remove: return r > op.last ? r - k : (r >= op.first ? -1 : r);
        case ModelOp::Move:
            if (r >= op.first && r <= op.last)
                return op.to + (r - op.first);
            if (r > op.last)
                r -= k;
            return r >= op.to ? r + k : r;
        default: return r;
        }
    };
    for (int& r : added_rows_)
        r = remap(r);
    added_rows_.erase(std::remove_if(added_rows_.begin(), added_rows_.end(), [](int r) { return r < 0; }),
                      added_rows_.end());
    if (op.kind == ModelOp::Insert)
        for (int r = op.first; r <= op.last; ++r)
            added_rows_.push_back(r);

    if (!transitions)
        return;
    for (const Live& l : live_)
    {
        const int moved_row = op.kind == ModelOp::Move && l.row >= op.first && l.row <= op.last;
        int kind = op.kind == ModelOp::Insert ? ListTransitions::AddDisplaced
                 : op.kind == ModelOp::Remove ? ListTransitions::RemoveDisplaced
                 : moved_row                   ? ListTransitions::Move
                                               : ListTransitions::MoveDisplaced;
        if (kind != ListTransitions::Move && !transitions->has(kind))
            kind = ListTransitions::Displaced;
        bool seen = false;
        for (Was& w : was_)
            if (w.copy == l.copy)
            {
                w.kind = kind;   // where it was before the first change still stands
                seen   = true;
            }
        if (!seen && l.row <= rows)
        {
            Was w;
            w.copy  = l.copy;
            w.at    = content_pos(l.row);
            w.cross = cross_of(l.row);
            w.kind = kind;
            was_.push_back(w);
        }
    }
}

// A copy whose row went: kept while `remove` plays or onRemove may delay it,
// and dropped otherwise.
void ListView::retire(size_t at)
{
    const bool keep = transitions ? transitions->has(ListTransitions::Remove) || delegate.removing
                                  : delegate.removing != nullptr;
    if (!keep)
    {
        release(at, false);
        return;
    }
    Dying d;
    d.copy  = live_[at].copy;
    d.at    = content_pos(live_[at].row);
    d.cross = cross_of(live_[at].row);
    d.size = row_size(live_[at].row);
    if (const Item* it = delegate.item ? delegate.item(d.copy) : nullptr)
    {
        d.opacity  = it->opacity;
        d.scale    = it->scale;
        d.rotation = it->rotation;
    }
    dying_.push_back(d);
    live_.erase(live_.begin() + (long)at);
}

void ListView::set_delay_remove(void* copy, bool on)
{
    for (Dying& d : dying_)
        if (d.copy == copy)
        {
            d.delay = on;
            want_next_frame();
            return;
        }
}

bool ListView::delay_remove(void* copy) const
{
    for (const Dying& d : dying_)
        if (d.copy == copy)
            return d.delay;
    return false;
}

bool ListView::run_events()
{
    bool ran = false;
    if (delegate.added)
    {
        const std::vector<void*> now = std::move(to_announce_);
        to_announce_.clear();
        for (void* copy : now)
            for (const Live& l : live_)
                if (l.copy == copy)
                {
                    delegate.added(copy);
                    ran = true;
                    break;
                }
    }
    to_announce_.clear();
    for (size_t i = 0; i < dying_.size(); ++i)
        if (!dying_[i].told)
        {
            dying_[i].told = true;
            if (delegate.removing)
            {
                delegate.removing(dying_[i].copy);
                ran = true;
            }
        }
    if (ran || !dying_.empty())
        stale_ = true;
    return ran;
}

// Copies whose rows went, where they were, until they may go.
void ListView::place_dying(const Ctx& c, float pos)
{
    const Rect vp = viewport_;
    for (size_t i = dying_.size(); i-- > 0;)
    {
        Dying& d = dying_[i];
        Item* const it = delegate.item ? delegate.item(d.copy) : nullptr;
        if (!it)
        {
            dying_.erase(dying_.begin() + (long)i);
            continue;
        }
        if (d.told && transitions && transitions->has(ListTransitions::Remove) && !d.started)
        {
            d.started = true;
            const Vec2 here = across() ? Vec2(d.at, d.cross) : Vec2(d.cross, d.at);
            transitions->start(it, ListTransitions::Remove, -1, here, here, c.scale);
        }
        const bool playing = d.started && transitions && transitions->running(it);
        // Gone once told, not delayed, and done playing.
        if (d.told && !d.delay && !playing)
        {
            if (transitions)
                transitions->forget(it);
            for (size_t k = children.size(); k-- > 0;)
                if (children[k] == it)
                {
                    repaint(this);   // a delegate let go (P1)
                    children.erase(children.begin() + (long)k);
                }
            if (reuse_items && delegate.pooled && delegate.reused)
            {
                // Set aside for the next row, as it was before it went.
                repaint(this);
                it->opacity  = d.opacity;
                it->scale    = d.scale;
                it->rotation = d.rotation;
                delegate.pooled(delegate.scope, d.copy);
                pool_.push_back(d.copy);
            }
            else if (delegate.drop)
                delegate.drop(delegate.scope, d.copy);
            dying_.erase(dying_.begin() + (long)i);
            continue;
        }
        Vec2 at = across() ? Vec2(d.at, d.cross) : Vec2(d.cross, d.at);
        if (transitions)
            transitions->shown(it, at, at);
        const Size s = it->measured();
        it->parent = this;
        children.push_back(it);
        const float along = across() ? at.x : at.y;
        it->arrange_to(c, turned_row(across() ? Rect{ vp.x + along - pos, vp.y + at.y - roundf(v_.pos), d.size, s.h }
                                           : Rect{ vp.x + at.x - roundf(h_.pos), vp.y + along - pos, s.w, d.size }));
    }
}

void ListView::paint(const Ctx& c)
{
    painted_once_ = true;
    // Rows changed after this frame's tick -- a timer's handler, applied in the
    // recompute after it: placed now, so nothing is painted where it was.
    if (visible && (stale_ || copies_stale_) && (viewport_.w > 0.0f || viewport_.h > 0.0f))
        replace_now(c);
    if (transitions)
        transitions->swap_shown();
    Flickable::paint(c);
    if (transitions)
        transitions->swap_shown();
}

void ListView::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (transitions)
        transitions->swap_shown();
    Flickable::hit(c, p, out);
    if (transitions)
        transitions->swap_shown();
}

//-----------------------------------------------------------------------------
// Sections
//-----------------------------------------------------------------------------

std::string ListView::section_of(int row) const
{
    if (!delegate.section || row < 0 || row >= rows)
        return std::string();
    return delegate.section(delegate.scope, row);
}

const std::string& ListView::section_kept(int row) const
{
    for (int i = 0; i < 2; ++i)
        if (sec_row_[i] == row)
            return sec_text_[i];
    // Over the earlier row of the two: a walk goes on from the later one.
    const int at  = sec_row_[0] <= sec_row_[1] ? 0 : 1;
    sec_row_[at]  = row;
    sec_text_[at] = section_of(row);
    return sec_text_[at];
}

bool ListView::starts_section(int row) const
{
    if (!delegate.section)
        return false;
    if (row == 0)
        return true;
    // Both rows in the two slots, each asked of the delegate only when it is
    // in neither: walking on, row r - 1 is the row the last call asked for.
    int a = sec_row_[0] == row ? 0 : sec_row_[1] == row ? 1 : -1;
    int b = sec_row_[0] == row - 1 ? 0 : sec_row_[1] == row - 1 ? 1 : -1;
    if (a < 0)
    {
        a            = b >= 0 ? 1 - b : 0;
        sec_row_[a]  = row;
        sec_text_[a] = section_of(row);
    }
    if (b < 0)
    {
        b            = 1 - a;
        sec_row_[b]  = row - 1;
        sec_text_[b] = section_of(row - 1);
    }
    return sec_text_[a] != sec_text_[b];
}

int ListView::head_index(int row) const
{
    for (size_t i = 0; i < heads_.size(); ++i)
        if (heads_[i].row == row)
            return (int)i;
    return -1;
}

void ListView::shift_heads(const ModelOp& op)
{
    const int k = op.last - op.first + 1;
    if (heads_.empty() || k <= 0)
        return;
    for (size_t i = heads_.size(); i-- > 0;)
    {
        Head& hd = heads_[i];
        switch (op.kind)
        {
        case ModelOp::Insert:
            if (hd.row >= op.first)
                hd.row += k;
            break;
        case ModelOp::Remove:
            if (hd.row >= op.first && hd.row <= op.last)
            {
                // Out of the children now: this frame may be painted before
                // the content is placed again.
                if (delegate.section_item)
                {
                    const Item* it = delegate.section_item(hd.copy);
                    for (size_t j = children.size(); j-- > 0;)
                        if (children[j] == it)
                        {
                            repaint(this);   // a delegate let go (P1)
                            children.erase(children.begin() + (long)j);
                        }
                }
                if (delegate.drop_section)
                    delegate.drop_section(delegate.scope, hd.copy);
                heads_.erase(heads_.begin() + (long)i);
            }
            else if (hd.row > op.last)
                hd.row -= k;
            break;
        case ModelOp::Move:
            if (hd.row >= op.first && hd.row <= op.last)
                hd.row = op.to + (hd.row - op.first);
            else
            {
                if (hd.row > op.last)
                    hd.row -= k;
                if (hd.row >= op.to)
                    hd.row += k;
            }
            break;
        default:
            break;
        }
    }
}

void ListView::drop_heads()
{
    for (Head& hd : heads_)
    {
        if (delegate.section_item)
        {
            const Item* it = delegate.section_item(hd.copy);
            for (size_t i = children.size(); i-- > 0;)
                if (children[i] == it)
                {
                    repaint(this);   // a delegate let go (P1)
                    children.erase(children.begin() + (long)i);
                }
        }
        if (delegate.drop_section)
            delegate.drop_section(delegate.scope, hd.copy);
    }
    heads_.clear();
    for (void** held : { &sticky_, &next_label_ })
    {
        if (!*held)
            continue;
        if (delegate.section_item)
        {
            const Item* it = delegate.section_item(*held);
            for (size_t i = children.size(); i-- > 0;)
                if (children[i] == it)
                {
                    repaint(this);   // a delegate let go (P1)
                    children.erase(children.begin() + (long)i);
                }
        }
        if (delegate.drop_section)
            delegate.drop_section(delegate.scope, *held);
        *held = nullptr;
    }
    sticky_text_.clear();
    next_text_.clear();
}

// A held label showing `text`: made the first time, told when it changes.
void* ListView::label_copy(void*& copy, std::string& shown, const std::string& text, const Ctx& c)
{
    if (!copy && delegate.make_section)
    {
        copy  = delegate.make_section(delegate.scope, text, &c);
        shown = text;
    }
    else if (copy && shown != text && delegate.section_text)
    {
        delegate.section_text(copy, text);
        shown = text;
    }
    return copy;
}

// The labels held at the viewport's ends, over the rows.
void ListView::place_labels(const Ctx& c, float pos)
{
    const Rect  vp     = viewport_;
    const float extent = across() ? vp.w : vp.h;
    const float cross  = across() ? vp.h : vp.w;
    if (!delegate.section || !delegate.make_section || !delegate.section_item || rows <= 0)
        return;
    Constraints con;
    con.max_w = across() ? kUnbounded : cross;
    con.max_h = across() ? cross : kUnbounded;
    auto put = [&](Item* it, float at, const Size& s) {
        it->parent = this;
        children.push_back(it);
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, turned(across() ? Rect{ vp.x + at, vp.y, across() ? s.w : s.h, s.h }
                                       : Rect{ vp.x, vp.y + at, s.w, s.h }));
    };

    if (section_labels & CurrentLabelAtStart)
    {
        const int   top  = row_at(pos);
        void* const copy = label_copy(sticky_, sticky_text_, section_of(top), c);
        if (copy)
        {
            Item* const it   = delegate.section_item(copy);
            const Size  s    = it->measure(c, con);
            const float size = across() ? s.w : s.h;
            float at = 0.0f;
            // The next section's first row pushes it off as it arrives.
            for (int r = top + 1; r < rows && row_start(r) - pos < extent; ++r)
                if (starts_section(r))
                {
                    at = std::min(0.0f, row_start(r) - pos - size);
                    break;
                }
            put(it, at, s);
        }
    }
    if (!(section_labels & CurrentLabelAtStart) && sticky_ && delegate.drop_section)
    {
        delegate.drop_section(delegate.scope, sticky_);
        sticky_ = nullptr;
        sticky_text_.clear();
    }
    if (section_labels & NextLabelAtEnd)
    {
        int bottom = row_before(pos + extent);
        int next   = -1;
        for (int r = bottom + 1; r < rows && r < bottom + 512; ++r)
            if (starts_section(r))
            {
                next = r;
                break;
            }
        if (next >= 0)
        {
            void* const copy = label_copy(next_label_, next_text_, section_of(next), c);
            if (copy)
            {
                Item* const it = delegate.section_item(copy);
                const Size  s  = it->measure(c, con);
                put(it, extent - (across() ? s.w : s.h), s);
            }
        }
        else if (next_label_ && delegate.drop_section)
        {
            delegate.drop_section(delegate.scope, next_label_);
            next_label_ = nullptr;
            next_text_.clear();
        }
    }
    else if (next_label_ && delegate.drop_section)
    {
        delegate.drop_section(delegate.scope, next_label_);
        next_label_ = nullptr;
        next_text_.clear();
    }
}

void ListView::restart(int now)
{
    drop_heads();
    release_all();
    was_.clear();
    added_rows_.clear();
    to_announce_.clear();
    populated_ = false;
    rows    = now < 0 ? 0 : now;
    changed_ = true;
    sizes_.assign((size_t)rows, -1.0f);
    sizes_changed_ = true;
    fw_valid_      = false;   // sizes_ was built anew: the trees too
    known_sum_ = 0.0;
    known_n_   = 0;
    counted_   = true;
    stale_     = true;
    if (current_ >= rows)
        current_ = rows - 1;
    if (current_ < 0 && rows > 0 && !current_cleared_)
        current_ = 0;
    rebuild_starts();
}

void ListView::follow_rows_changed(const ModelOp& op)
{
    if (current_ < 0)
        return;
    const int k = op.last - op.first + 1;
    switch (op.kind)
    {
    case ModelOp::Insert:
        if (current_ >= op.first)
            current_ += k;
        break;
    case ModelOp::Remove:
        if (current_ > op.last)
            current_ -= k;
        else if (current_ >= op.first)
            current_ = std::min(op.first, rows - k - 1);
        break;
    case ModelOp::Move:
        if (current_ >= op.first && current_ <= op.last)
            current_ = op.to + (current_ - op.first);
        else
        {
            if (current_ > op.last)
                current_ -= k;
            if (current_ >= op.to)
                current_ += k;
        }
        break;
    default:
        break;
    }
}

void ListView::model_ops(const ModelOp* ops, size_t n, int now)
{
    if (!counted_)
    {
        restart(now);
        return;
    }
    // Rows whose data changed, and nothing else: their copies were told
    // (delegate.changed), and a copy that comes out a different size sends the
    // touch-up to a full placement -- the rows stay where they are otherwise. A
    // section's text, and a masonry's rows with no copy, are only worked out
    // by a full placement.
    bool only_changes = n > 0 && !masonry_ && !delegate.make_section;
    for (size_t i = 0; i < n && only_changes; ++i)
        if (ops[i].kind != ModelOp::Change)
            only_changes = false;
    for (size_t i = 0; i < n; ++i)
    {
        const ModelOp& op = ops[i];
        const int      k  = op.last - op.first + 1;
        if (op.kind == ModelOp::Insert || op.kind == ModelOp::Remove || op.kind == ModelOp::Move)
        {
            note_positions(op);
            follow_rows_changed(op);
        }
        // Labels go with their rows; the next placement decides whether each
        // still starts a section, and with which text.
        shift_heads(op);
        switch (op.kind)
        {
        case ModelOp::Insert:
            if (op.first < 0 || op.first > rows || k <= 0)
            {
                restart(now);
                return;
            }
            for (Live& l : live_)
                if (l.row >= op.first)
                {
                    l.row += k;
                    if (delegate.index)
                        delegate.index(l.copy, l.row);
                }
            sizes_.insert(sizes_.begin() + op.first, (size_t)k, -1.0f);
            sizes_changed_ = true;
            fw_valid_      = false;
            rows += k;
            break;

        case ModelOp::Remove:
            if (op.first < 0 || op.last >= rows || k <= 0)
            {
                restart(now);
                return;
            }
            for (size_t at = live_.size(); at-- > 0;)
            {
                Live& l = live_[at];
                if (l.row >= op.first && l.row <= op.last)
                    retire(at);
                else if (l.row > op.last)
                {
                    l.row -= k;
                    if (delegate.index)
                        delegate.index(l.copy, l.row);
                }
            }
            fw_valid_ = false;   // before the sizes go: no tree is kept up for rows about to leave it
            for (int r = op.first; r <= op.last; ++r)
                set_size(r, -1.0f);
            sizes_.erase(sizes_.begin() + op.first, sizes_.begin() + op.last + 1);
            sizes_changed_ = true;
            fw_valid_      = false;
            rows -= k;
            break;

        case ModelOp::Move:
        {
            if (op.first < 0 || op.last >= rows || k <= 0 || op.to < 0 || op.to + k > rows)
            {
                restart(now);
                return;
            }
            for (Live& l : live_)
            {
                int r = l.row;
                if (r >= op.first && r <= op.last)
                    r = op.to + (r - op.first);
                else
                {
                    if (r > op.last)
                        r -= k;
                    if (r >= op.to)
                        r += k;
                }
                if (r != l.row)
                {
                    l.row = r;
                    if (delegate.index)
                        delegate.index(l.copy, r);
                }
            }
            std::sort(live_.begin(), live_.end(), [](const Live& a, const Live& b) { return a.row < b.row; });
            std::vector<float> part(sizes_.begin() + op.first, sizes_.begin() + op.last + 1);
            sizes_.erase(sizes_.begin() + op.first, sizes_.begin() + op.last + 1);
            sizes_.insert(sizes_.begin() + op.to, part.begin(), part.end());
            sizes_changed_ = true;
            fw_valid_      = false;
            break;
        }

        case ModelOp::Change:
            for (Live& l : live_)
                if (l.row >= op.first && l.row <= op.last && delegate.changed)
                    delegate.changed(l.copy, op.fields);
            // A masonry places every row after it by its height, so a row
            // with no copy is measured again rather than kept as it was.
            if (masonry_)
                for (int r = op.first; r <= op.last && r < rows; ++r)
                    if (live_index(r) < 0 && sizes_[(size_t)r] >= 0.0f)
                        set_size(r, -1.0f);
            break;

        case ModelOp::Reset:
        default:
            restart(now);
            return;
        }
    }
    if (rows != now)
    {
        restart(now);
        return;
    }
    if (current_ < 0 && rows > 0 && !current_cleared_)
        current_ = 0;
    if (only_changes)
    {
        copies_stale_ = true;
        want_next_frame();
        return;
    }
    rebuild_starts();
    stale_   = true;
    changed_ = true;
    want_next_frame();
}

void ListView::set_count(int now)
{
    if (now < 0)
        now = 0;
    if (!counted_)
    {
        restart(now);
        return;
    }
    if (now == rows)
        return;
    ModelOp op;
    if (now > rows)
    {
        op.kind  = ModelOp::Insert;
        op.first = rows;
        op.last  = now - 1;
    }
    else
    {
        op.kind  = ModelOp::Remove;
        op.first = now;
        op.last  = rows - 1;
    }
    model_ops(&op, 1, now);
}

void* ListView::copy_at(int row) const
{
    const int at = live_index(row);
    return at >= 0 ? live_[(size_t)at].copy : nullptr;
}

Item* ListView::item_at_index(int row) const
{
    const void* const copy = copy_at(row);
    return (copy && delegate.item) ? delegate.item(const_cast<void*>(copy)) : nullptr;
}

void* ListView::keep_copy(int row, const Ctx& c)
{
    if (row < 0 || row >= rows)
        return nullptr;
    if (void* have = copy_at(row))
        return have;
    void* copy = obtain(row, c);
    stale_ = true;   // placed with the others in the next tick
    want_next_frame();
    return copy;
}

int ListView::index_at(float px, float py) const
{
    // Right to left, the point is turned over as the placement is: a
    // horizontal list's x differs there (the content's start at 0, running
    // into negative x -- see Flickable::flip_x), and a grid's x is turned over
    // about the middle of the view.
    if (reflects())
    {
        if (across())
            px = -px;
        else
            px = viewport_.w - px + 2.0f * h_.pos;
    }
    const float p = across() ? px : py;
    if (rows <= 0 || p < 0.0f || (!list_starts() && (size_t)rows >= starts_.size()) || p >= row_start(rows))
        return -1;
    // Over the header or the leading margin: no row (it was row 0).
    if (p < row_start(0))
        return -1;
    int r = row_at(p);
    if (masonry_)
    {
        // Rows that could reach `p` start no more than the tallest row above it.
        const float q   = across() ? py : px;
        const float w   = cell_cross_ + cross_gap_;
        const int   col = w > 0.0f ? (int)floorf(q / w) : 0;
        if (col < 0 || col >= cols_ || q - (float)col * w >= cell_cross_)
            return -1;
        for (int k = r; k >= 0 && starts_[(size_t)k] >= p - tallest_ - 0.5f; --k)
            if (col_of_[(size_t)k] == col && p >= starts_[(size_t)k] && p < starts_[(size_t)k] + row_size(k))
                return k;
        return -1;
    }
    if (grid_)
    {
        const float q   = across() ? py : px;
        const int   col = cell_cross_ > 0.0f ? (int)floorf(q / cell_cross_) : 0;
        if (col < 0 || col >= cols_)
            return -1;
        r = (r / cols_) * cols_ + col;
        return r < rows ? r : -1;
    }
    return p < row_start(r) + row_size(r) ? r : -1;
}

//-----------------------------------------------------------------------------
// Positioning
//-----------------------------------------------------------------------------

void ListView::position_view_at_index(int row, int mode)
{
    pending_row_  = row;
    pending_mode_ = mode;
    pending_edge_ = 0;
    // Whatever moved the content stops, as cancelFlick(): a coast left
    // running (only its velocity zeroed) went on along its curve from the
    // next frame and took the list straight back from the row it was put at.
    h_.halt();
    v_.halt();
    // ...and the view no longer goes after the current row (the move reason
    // is Other from here): `currentIndex = 40; positionViewAtBeginning()`
    // glided back to row 40 from the place it had just been put at, for as
    // long as the glide to the current row had not ended.
    track_ = false;
    stale_ = true;
    want_next_frame();
}

// The very start and end of the content, header and footer included.
void ListView::position_view_at_beginning()
{
    position_view_at_index(0, Beginning);
    pending_edge_ = -1;
}

void ListView::position_view_at_end()
{
    position_view_at_index(rows - 1, End);
    pending_edge_ = 1;
}

float ListView::pending_target(float extent) const
{
    const int   r     = pending_row_ < 0 ? 0 : (pending_row_ >= rows ? rows - 1 : pending_row_);
    const float start = row_start(r);
    const float size  = row_size(r);
    const float now   = axis_pos();
    float to = start;
    switch (pending_mode_)
    {
    case Center:  to = start + size * 0.5f - extent * 0.5f; break;
    case End:     to = start + size - extent;               break;
    case Visible:
        if (start + size > now && start < now + extent)
            to = now;   // some of it shows already
        else
            to = start < now ? start : start + size - extent;
        break;
    case Contain:
        if (start < now)
            to = start;
        else if (start + size > now + extent)
            to = start + size - extent;
        else
            to = now;
        break;
    default:      to = start;                               break;
    }
    const float max = std::max(0.0f, content_end() - extent);
    if (pending_edge_ < 0)
        return 0.0f;
    if (pending_edge_ > 0)
        return max;
    return to < 0.0f ? 0.0f : (to > max ? max : to);
}

//-----------------------------------------------------------------------------
// The current row
//-----------------------------------------------------------------------------

void ListView::set_current_index(int row)
{
    current_cleared_ = row < 0;
    if (row < -1)
        row = -1;
    if (row >= rows && counted_)
        row = rows - 1;
    if (row == current_)
        return;
    current_ = row;
    track_   = true;
    // A place written before this is not a reason to stay there: only one
    // written after it is (`contentY = 0; currentIndex = 40` goes to row 40).
    content_written_ = false;
    opening_ = !placed_once_;
    want_next_frame();
}

void ListView::increment_current_index()
{
    if (rows <= 0)
        return;
    int next = current_ + 1;
    if (next >= rows)
        next = key_navigation_wraps ? 0 : rows - 1;
    set_current_index(next);
}

void ListView::decrement_current_index()
{
    if (rows <= 0)
        return;
    // From the first row, or from no row at all, there is nowhere back to go
    // unless it wraps, as decrementCurrentIndex(): with no current row
    // (-1) it picked row 0, and Up on a list with nothing current did too.
    if (current_ <= 0 && !key_navigation_wraps)
        return;
    int next = current_ - 1;
    if (next < 0)
        next = rows - 1;
    set_current_index(next);
}

bool ListView::key_press(const Ctx&, KeyEvent& ev)
{
    if (!key_navigation_enabled || rows <= 0)
        return false;
    // Right to left (layoutDirection, turned over again by mirroring), Right
    // goes towards the start, as the keys do.
    const bool back_to_front = right_to_left != mirrored();
    const int  line = grid_ ? cols_ : 1;
    int step = 0;
    if (across())
    {
        if (ev.key == keys::Key_Right) step = back_to_front ? -line : line;
        if (ev.key == keys::Key_Left)  step = back_to_front ? line : -line;
        if (grid_ && ev.key == keys::Key_Down) step = 1;
        if (grid_ && ev.key == keys::Key_Up)   step = -1;
    }
    else
    {
        if (ev.key == keys::Key_Down) step = line;
        if (ev.key == keys::Key_Up)   step = -line;
        if (grid_ && ev.key == keys::Key_Right) step = back_to_front ? -1 : 1;
        if (grid_ && ev.key == keys::Key_Left)  step = back_to_front ? 1 : -1;
    }
    if (step == 0)
        return false;
    const int was = current_;
    if (step == 1)
        increment_current_index();
    else if (step == -1)
        decrement_current_index();
    else
    {
        // A line on or back. Off the grid, wrapping goes to the first cell
        // going on and the last going back, as moveCurrentIndexUp/Down
        // do: the remainder put a partial last line's cells
        // in another column (review 2026-11-22b #3).
        const int to = current_ + step;
        if (to >= 0 && to < rows)
            set_current_index(to);
        else if (key_navigation_wraps)
            set_current_index(step > 0 ? 0 : rows - 1);
    }
    // At an end it cannot pass, the key is not taken: what holds the view may
    // move focus on.
    return current_ != was;
}

// Where along the viewport a row is placed when it is the one in view: at the
// start, or at the highlight range's beginning.
float ListView::range_begin(float extent) const
{
    if (highlight_range_mode == NoHighlightRange)
        return 0.0f;
    return std::min(std::max(preferred_highlight_begin, 0.0f), extent);
}

float ListView::aligned(int row, float extent) const
{
    return row_start(row) - range_begin(extent);
}

// The position that shows the current row as the range mode wants it.
float ListView::track_target(float extent) const
{
    const int   r     = current_ >= rows ? rows - 1 : current_;
    const float start = row_start(r);
    const float size  = row_size(r);
    const float now   = axis_pos();
    float to = now;
    if (highlight_range_mode == StrictlyEnforceRange)
        to = start - range_begin(extent);
    else if (highlight_range_mode == ApplyRange)
    {
        const float b = range_begin(extent);
        const float e = std::max(preferred_highlight_end, b + size);
        if (start < now + b)
            to = start - b;
        else if (start + size > now + e)
            to = start + size - e;
    }
    else
    {
        // The first row brings the header and the margin before it into view
        // with it, and the last one the footer and the margin after, 
        // views do (showHeaderForIndex, showFooterForIndex): going up to the
        // first row with the keys left the header just out of sight.
        const int line = grid_ && cols_ > 0 ? cols_ : 1;
        float from = start, end = start + size;
        if (r / line == 0)
            from = 0.0f;
        else if (r / line == (rows - 1) / line)
            end = content_end();
        if (from < now)
            to = from;
        else if (end > now + extent)
            to = end - extent;
    }
    const float max = std::max(0.0f, content_end() - extent);
    return to < 0.0f ? 0.0f : (to > max ? max : to);
}

// The row a position lines up best with.
int ListView::nearest_row(float pos, float extent) const
{
    if (rows <= 0)
        return -1;
    const float at = pos + range_begin(extent);
    int r = row_at(at);
    if (r < rows - 1 && at > row_start(r) + (row_size(r) + spacing) * 0.5f)
        ++r;
    return r;
}

//-----------------------------------------------------------------------------
// Placing the rows
//-----------------------------------------------------------------------------

// What a row's delegate is measured against: `con` a list's (and the header's
// and footer's), `cell` a grid's or a masonry's.
void ListView::row_constraints(Constraints& con, Constraints& cell) const
{
    const Rect  vp    = viewport_;
    const float cross = across() ? vp.h : vp.w;
    con       = Constraints{};
    con.max_w = across() ? kUnbounded : cross;
    con.max_h = across() ? cross : kUnbounded;
    cell      = con;
    if (grid_)
    {
        cell.max_w = across() ? cell_main_ : cell_cross_;
        cell.max_h = across() ? cell_cross_ : cell_main_;
    }
    if (masonry_)
        cell.min_w = cell.max_w = cell_cross_;   // the delegate is given the column's width, exactly
}

// Placed again with nothing about the placement changed -- the same viewport,
// position, rows and layout generation, no property of the view's own written,
// no transition, section, highlight, header or footer to move -- the window is the one
// placed last time: only what changed inside the copies is arranged again, at
// the places they had. A layout pass reaches the view for any mark under it --
// a scroll bar moved, a copy given a new row -- and placing every row again
// for each one, once per layout pass, was 3-4 placements a scrolling frame in
// An app's grid, about 1 ms each on the phone's small cores (2026-10-31).
ListView::PlaceKey ListView::place_key() const
{
    PlaceKey k;
    const float f[] = { spacing, cache_buffer, margin_top, margin_bottom, margin_left, margin_right,
                        fixed_size, preferred_highlight_begin, preferred_highlight_end, cell_main_,
                        cell_cross_, cross_gap_ };
    const int   i[] = { (vertical ? 1 : 0) | (right_to_left ? 2 : 0) | (mirrored() ? 4 : 0), rows, current_, highlight_range_mode, section_labels,
                        header_positioning, footer_positioning, cols_,
                        highlight_follows_current_item ? 1 : 0, pass_mirror_ ? 1 : 0, pass_inherit_ ? 1 : 0 };
    void* const p[] = { highlight, header, footer, transitions, delegate.scope, (void*)delegate.item };
    static_assert(sizeof f / sizeof f[0] <= 16 && sizeof i / sizeof i[0] <= 12 && sizeof p / sizeof p[0] <= 6,
                  "PlaceKey is too small");
    for (size_t n = 0; n < sizeof f / sizeof f[0]; ++n)
        k.f[n] = f[n];
    for (size_t n = 0; n < sizeof i / sizeof i[0]; ++n)
        k.i[n] = i[n];
    for (size_t n = 0; n < sizeof p / sizeof p[0]; ++n)
        k.p[n] = p[n];
    return k;
}

bool ListView::touch_up_ok()
{
    const bool own = take_relayout_self();   // asked every time: a full placement clears it as well
    if (own || !placed_once_ || !counted_ || stale_ || changed_ || pending_row_ >= 0 || track_ ||
        !incremental_layout() || layout_generation() != placed_layout_gen_ || !(viewport_ == placed_vp_) ||
        h_.pos != h_.placed || v_.pos != v_.placed || content_width != placed_cw_ ||
        content_height != placed_ch_ || !dying_.empty() || !was_.empty() || !added_rows_.empty() ||
        !window_settled_ || axis_pos() != window_pos_ || !(place_key() == placed_key_))
        return false;
    // A section label that changed may change its row's size, and the labels
    // held at the ends are placed with them: placed again, all of it.
    if (delegate.section_item)
    {
        for (const Head& h : heads_)
            if (h.copy && delegate.section_item(h.copy)->layout_marked())
                return false;
        if (sticky_ && delegate.section_item(sticky_)->layout_marked())
            return false;
        if (next_label_ && delegate.section_item(next_label_)->layout_marked())
            return false;
    }
    // A copy on its way somewhere is shown where its run has it, not where it
    // was placed.
    if (transitions)
        for (const Live& l : live_)
            if (Item* const it = delegate.item ? delegate.item(l.copy) : nullptr)
                if (transitions->running(it))
                    return false;
    return true;
}

// A header or footer whose content changed, at the place it had: false when it
// measures a different length, which moves the rows.
bool ListView::touch_up_end(const Ctx& c, Item* it, float placed_len, Rect& at, const Constraints& con)
{
    if (!it || !it->layout_marked())
        return true;
    if (!it->laid_out() || at.w < 0.0f)
        return false;
    const Size s = it->measure(c, con);
    if ((across() ? s.w : s.h) != placed_len)
        return false;
    if (across())
        at.h = s.h;
    else
        at.w = s.w;
    it->resolve_mirror(pass_mirror_, pass_inherit_);
    it->arrange_to(c, turned(at));
    return true;
}

// False, part done, when a full placement is wanted after all: a copy measured
// a different size, or one shows that was not placed. Only what was marked is
// arranged: arrange_to() leaves anything else where it is anyway -- the same
// rectangle, the same layout generation -- so skipping it is the same result
// without the walk.
bool ListView::touch_up(const Ctx& c)
{
    Constraints con, cell;
    row_constraints(con, cell);
    const Constraints& row_con = (grid_ || masonry_) ? cell : con;
    for (Live& l : live_)
    {
        Item* const it = delegate.item ? delegate.item(l.copy) : nullptr;
        if (!it)
            continue;
        if (!it->layout_marked())
        {
            if (!l.placed && it->laid_out())
                return false;
            continue;
        }
        const Size  s    = it->measure(c, row_con);
        const int   hi   = head_index(l.row);
        const float head = hi >= 0 ? heads_[(size_t)hi].size : 0.0f;
        const float main = head + (fixed_size >= 0.0f ? fixed_size : std::max(across() ? s.w : s.h, 0.0f));
        if ((size_t)l.row >= sizes_.size() || sizes_[(size_t)l.row] != main)
            return false;
        if (!it->laid_out())
            continue;
        if (!l.placed)
            return false;
        Rect r = l.at;
        if (across())
            r.h = s.h;
        else if (!masonry_)
            r.w = s.w;
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, turned_row(r));
        l.at = r;
    }
    if (!touch_up_end(c, header, placed_head_, head_at_, con) ||
        !touch_up_end(c, footer, placed_foot_, foot_at_, con))
        return false;
    // Where the highlight is: it moves on its own, in tick().
    if (highlight)
        place_highlight(c, roundf(axis_pos()));
    copies_stale_ = false;
#if defined(DIL_HOOKS)
    ++counters().view_touch_ups;
#endif
    return true;
}

void ListView::place_content(const Ctx& c)
{
    // Right to left: placed turned over, and a horizontal list's content runs
    // from the right -- dragged, thrown and read back (contentX) that way.
    reflect_ = reflects();
    flip_x   = reflect_ && across();
    if (touch_up_ok())
    {
        DIL_TRACE("view touch-up");
        if (touch_up(c))
            return;
    }
    DIL_TRACE("view place");
#if defined(DIL_HOOKS)
    ++counters().view_places;
#endif
    ChildrenWatch watch(this, children);   // delegates made and let go: drawn anew (P1)
    sec_row_[0] = sec_row_[1] = -1;        // section texts are kept for this placement only
    if (!counted_ && delegate.count)
        restart(delegate.count(delegate.scope));
    stale_        = false;
    copies_stale_ = false;
    take_relayout_self();

    const Rect  vp     = viewport_;
    const float extent = across() ? vp.w : vp.h;
    const float cross  = across() ? vp.h : vp.w;

    Constraints con, cell;
    row_constraints(con, cell);
    if (masonry_)
    {
        if (fabsf(measured_cross_ - cell_cross_) > 0.5f)
        {
            // A new column width: every height is measured again.
            measured_cross_ = cell_cross_;
            for (int r = 0; r < rows; ++r)
                if (sizes_[(size_t)r] >= 0.0f)
                    set_size(r, -1.0f);
        }
    }
    const Constraints& row_con = (grid_ || masonry_) ? cell : con;

    // Before the first row: the header, and the highlight range's beginning
    // when it is enforced, so the first row can come to rest there. After the
    // last: the footer, and what lets the last row reach the range.
    lead_ = margin_lead();
    tail_ = margin_tail();
    placed_head_ = placed_foot_ = 0.0f;
    if (header && header->laid_out())
    {
        const Size s = header->measure(c, con);
        placed_head_ = across() ? s.w : s.h;
        lead_ += placed_head_;
    }
    if (footer && footer->laid_out())
    {
        const Size s = footer->measure(c, con);
        placed_foot_ = across() ? s.w : s.h;
        tail_ += placed_foot_;
    }
    if (highlight_range_mode == StrictlyEnforceRange)
    {
        // ...which is the last row with its start at the range's beginning,
        // where the current row always stands. It was the range's END the
        // last row's start could reach, so with a range as tall as a row --
        // `preferredHighlightEnd: begin + rowHeight`, the usual example -- the
        // last rows stopped a row short of the beginning, and with a wider
        // range further (review 2026-11-11g).
        const float b    = range_begin(extent);
        const float last = (grid_ || masonry_ || rows <= 0) ? estimate() : row_size(rows - 1);
        lead_ += b;
        tail_ += std::max(0.0f, extent - b - last);
    }

    rebuild_starts();

    // Rows went away and left the position past the end: back inside at once,
    // rather than springing back, unless a finger or a flick has it.
    if (changed_)
    {
        changed_ = false;
        Motion& m = across() ? h_ : v_;
        const float max = std::max(0.0f, content_end() - extent);
        if (!m.dragging && m.vel == 0.0f && !m.gliding && m.pos > max)
            m.pos = max;
    }

    // The row at the start of the viewport, and how far into it: where it is on
    // screen stays put while the rows around it are measured.
    float      pos     = axis_pos();
    int        anchor  = row_at(pos);
    float      into    = rows > 0 ? pos - row_start(anchor) : 0.0f;
    const bool placing = pending_row_ >= 0 && rows > 0;

    // Nothing measured yet: one row first, for an estimate of the rest.
    if (rows > 0 && fixed_size < 0.0f && known_n_ == 0)
    {
        const int r = placing ? (pending_row_ >= rows ? rows - 1 : pending_row_) : anchor;
        void* copy = live_index(r) >= 0 ? copy_at(r) : obtain(r, c);
        if (copy && delegate.item)
        {
            const Size s = delegate.item(copy)->measure(c, row_con);
            set_size(r, std::max(across() ? s.w : s.h, 0.0f));
            rebuild_starts();
        }
    }

    if (added_rows_.size() > 1)
        std::sort(added_rows_.begin(), added_rows_.end());   // looked up by row below

    int  first = 0, last = -1;
    bool settled = false;   // a pass that changed no row's size: the window is what another placement would make
    bool cut     = false;   // ...and none left out for being unmeasured, to come in at the next placement
    for (int pass = 0; pass < 8; ++pass)
    {
        if (placing)
            pos = pending_target(extent);
        else if (rows > 0)
        {
            // The anchor measured smaller than the estimate the position was
            // taken against: the viewport starts in a later row. Not past a
            // row that is 0 with nothing into it: rows measured before their
            // children were laid out (a height read from a child's frame) all
            // came out 0, and the anchor walked to the last one -- so when
            // they measured their real heights the list opened at its end.
            while (!masonry_ && anchor < rows - 1 && into > 0.0f && into >= row_size(anchor) + spacing)
            {
                into -= row_size(anchor) + spacing;
                ++anchor;
            }
            pos = row_start(anchor) + into;
        }

        // A row starting exactly where the viewport and its cache end does not
        // show, so it has no copy.
        first = rows > 0 ? row_at(pos - cache_buffer - (masonry_ ? tallest_ : 0.0f)) : 0;
        last  = rows > 0 ? row_before(pos + extent + cache_buffer) : -1;
        if (grid_)
            first = (first / cols_) * cols_;   // the whole line
        if (masonry_ && first > 0)
        {
            // The rows above the window measured at this width before any of
            // them is placed, so the columns they went to stay where they are.
            const int before = known_n_;
            measure_ahead(c, first, cell);
            if (known_n_ != before)
            {
                rebuild_starts();
                if (pass < 7)
                    continue;
            }
        }
        if (last - first + 1 > kMaxLive)
            last = first + kMaxLive - 1;
        const float est = std::max(estimate(), kMinRow);
        if (rows > 0 && fixed_size < 0.0f && known_n_ < rows)
        {
            // The estimate says more rows than can fit -- an estimate of 0
            // from empty delegates: rows not measured yet are let in a
            // window's worth at a time. Only those are counted. Counting the
            // measured ones too cut the window short when the estimate was
            // too large instead: rows measured once while their text had no
            // width yet (a width bound to the list's, read a layout late)
            // stayed that tall out of view, the average said a few rows
            // fill the window, and a row the window plainly reached was
            // never copied -- so never measured again, and the list showed
            // its first rows and nothing under them until it was scrolled.
            const int budget  = (int)((extent + 2.0f * cache_buffer) / est) + 1;
            int       unknown = 0;
            for (int r = first; r <= last; ++r)
                if (sizes_[(size_t)r] < 0.0f && ++unknown > budget)
                {
                    last = r - 1;
                    cut  = true;
                    break;
                }
        }

        // What left the window goes first, so a view that reuses copies hands
        // those to the rows that came in.
        for (size_t i = live_.size(); i-- > 0;)
            if ((live_[i].row < first || live_[i].row > last) && !persisted(live_[i].row))
                release(i, true);

        // Labels of sections out of the window go too.
        for (size_t i = heads_.size(); i-- > 0;)
            if (heads_[i].row < first || heads_[i].row > last)
            {
                if (delegate.drop_section)
                    delegate.drop_section(delegate.scope, heads_[i].copy);
                heads_.erase(heads_.begin() + (long)i);
            }

        bool changed = false;
        for (int r = first; r <= last; ++r)
        {
            void* copy = live_index(r) >= 0 ? copy_at(r) : obtain(r, c);
            if (!copy || !delegate.item)
                continue;
            if (!added_rows_.empty())
            {
                // Sorted at the top of this placement: a search, not a walk of
                // every row a bulk insert added for each row of the window.
                const auto ai = std::lower_bound(added_rows_.begin(), added_rows_.end(), r);
                if (ai != added_rows_.end() && *ai == r)
                {
                    added_rows_.erase(ai);
                    if (delegate.added)
                        to_announce_.push_back(copy);
                    if (transitions && transitions->has(ListTransitions::Add))
                    {
                        Was w;
                        w.copy = copy;
                        w.at   = -1.0f;
                        w.kind = ListTransitions::Add;
                        was_.push_back(w);
                    }
                }
            }
            const Size s = delegate.item(copy)->measure(c, row_con);

            // A section's first row carries its label, inline, before it.
            float head = 0.0f;
            int   at   = head_index(r);
            const bool labelled = (section_labels & InlineLabels) && delegate.make_section &&
                                  delegate.section_item && starts_section(r);
            if (labelled)
            {
                const std::string text = section_kept(r);
                if (at < 0)
                {
                    Head hd;
                    hd.row  = r;
                    hd.copy = delegate.make_section(delegate.scope, text, &c);
                    heads_.push_back(hd);
                    at = (int)heads_.size() - 1;
                }
                else if (delegate.section_text)
                {
                    delegate.section_text(heads_[(size_t)at].copy, text);
                }
                if (heads_[(size_t)at].copy)
                {
                    const Size hs = delegate.section_item(heads_[(size_t)at].copy)->measure(c, con);
                    head = across() ? hs.w : hs.h;
                    heads_[(size_t)at].size = head;
                }
            }
            else if (at >= 0)
            {
                if (delegate.drop_section)
                    delegate.drop_section(delegate.scope, heads_[(size_t)at].copy);
                heads_.erase(heads_.begin() + at);
            }

            const float main = head + (fixed_size >= 0.0f ? fixed_size
                                                          : std::max(across() ? s.w : s.h, 0.0f));
            if (sizes_[(size_t)r] != main)
            {
                set_size(r, main);
                changed = true;
            }
        }
        if (!changed)
        {
            settled = true;
            break;
        }
        rebuild_starts();
    }
    // A row added out of the window is not one that was added in view: it
    // plays no `add` and says no onAdd when it is scrolled to later, 
    // views run both only for the items an insertion itself makes. Left on
    // the list, such a row also kept every later layout pass from the
    // touch-up (touch_up_ok()) for good -- a log appended to under the window
    // placed all its rows again each pass (review 2026-12-11 B1). The rows a
    // cut window left for the next placement stay.
    if (!added_rows_.empty())
    {
        const int keep_from = cut ? last + 1 : rows;
        const int keep_to   = cut ? last + kMaxLive : rows;
        added_rows_.erase(std::remove_if(added_rows_.begin(), added_rows_.end(),
                                         [&](int r) { return r < keep_from || r > keep_to; }),
                          added_rows_.end());
    }
    pending_row_ = -1;
    set_axis_pos(pos);
    // Where the window was worked out, which may not be where the content ends
    // up: going to the current row below can move it.
    window_pos_     = axis_pos();
    window_settled_ = settled && !cut;

    // The current row changed: the view goes to it. The first time the content
    // is placed, at once; afterwards, gliding, with the target worked out again
    // as rows on the way are measured.
    Motion& m = across() ? h_ : v_;
    // A finger that takes the content has it: let go, the list stays where
    // it was left instead of gliding back to the current row (
    // moveReason is Mouse from the press on).
    if (m.dragging)
        track_ = false;
    // ...and so does a place written since the row was made current
    // (`currentIndex = 40; contentY = 0`): it should stay at 0, where DIL went
    // back to row 40 for as long as its glide there had not ended. Not while
    // the view opens on its current row, which a `contentY:` binding's first
    // value would otherwise undo.
    if (content_written_)
    {
        content_written_ = false;
        if (placed_once_ && !(opening_ && !painted_once_))
            track_ = false;
    }
    if (track_ && current_ >= 0 && rows > 0 && !m.dragging)
    {
        const float to = track_target(extent);
        const bool opening = !placed_once_ || (opening_ && !painted_once_);
        if (opening)
        {
            // The row it opens on: at once, and again at the next placement
            // until it has been painted -- the first placements can come
            // before the rows and the highlight range have their sizes
            // (bindings that read the view's own height), and a jump made then
            // lands short. A row made current once the view is placed glides,
            // painted or not (a page not shown, a headless test).
            if (fabsf(m.pos - to) >= 0.5f)
                stale_ = true;   // the window is placed again, at the new position
            m.pos = to;
            pos   = to;
        }
        else if (m.gliding)
        {
            m.to = to;
        }
        else if (fabsf(m.pos - to) >= 0.5f)
        {
            const float dist = fabsf(to - m.pos);
            const float secs = highlight_move_duration >= 0
                             ? (float)highlight_move_duration / 1000.0f
                             : dist / std::max(highlight_move_velocity * c.scale, 1.0f);
            glide(m, to, std::min(secs, 1.5f));
        }
        if (!opening && !m.gliding && fabsf(m.pos - to) < 0.5f)
            track_ = false;
    }

    // Strictly enforced, the row in the range is the current one while the
    // content is moved by a finger or a flick.
    if (highlight_range_mode == StrictlyEnforceRange && rows > 0 && (m.dragging || m.vel != 0.0f))
    {
        int r = row_at(pos + range_begin(extent));
        if (grid_)
            r = std::min(rows - 1, (r / cols_) * cols_ + (current_ < 0 ? 0 : current_ % cols_));
        current_ = r;
    }

    // Copies beyond the cache go, back to the pool or destroyed.
    for (size_t i = live_.size(); i-- > 0;)
        if ((live_[i].row < first || live_[i].row > last) && !persisted(live_[i].row))
            release(i, true);

    const bool first_population = transitions && !populated_ && rows > 0;
    if (rows > 0)
        populated_ = true;
    // Where things are put, at whole pixels of scroll (P1, "Paint caches" in
    // dil.cpp): `pos` itself stays exact for everything else.
    const float pos_px = roundf(pos);
    const float v_px   = roundf(v_.pos), h_px = roundf(h_.pos);
    children.clear();
    if (highlight && current_ >= 0 && current_ < rows)
    {
        highlight->parent = this;
        children.push_back(highlight);
    }
    for (Live& l : live_)
    {
        Item* const it = delegate.item ? delegate.item(l.copy) : nullptr;
        if (!it)
            continue;
        l.placed = false;
        float head = 0.0f;
        const int hi = head_index(l.row);
        if (hi >= 0 && heads_[(size_t)hi].copy && delegate.section_item)
        {
            Item* const label = delegate.section_item(heads_[(size_t)hi].copy);
            head = heads_[(size_t)hi].size;
            const Size  ls = label->measured();
            const float la = row_start(l.row) - pos_px;
            label->parent  = this;
            children.push_back(label);
            label->resolve_mirror(pass_mirror_, pass_inherit_);
            label->arrange_to(c, turned(across() ? Rect{ vp.x + la, vp.y - v_px, head, ls.h }
                                              : Rect{ vp.x - h_px, vp.y + la, ls.w, head }));
        }
        it->parent = this;
        children.push_back(it);
        if (!it->laid_out())
            continue;
        const Size  s      = it->measured();
        float       at     = row_start(l.row) - pos_px + head;
        const float sz     = row_size(l.row) - head;
        const float scroll = across() ? -v_px : -h_px;
        const float place  = cross_of(l.row);
        float       cr     = scroll + place;
        if (transitions)
        {
            const float dest = row_start(l.row) + head;
            Vec2 to   = across() ? Vec2(dest, place) : Vec2(place, dest);
            // Due a run: it was somewhere else before the rows changed, it was
            // just inserted, or the rows are being shown for the first time.
            for (size_t wi = 0; wi < was_.size(); ++wi)
                if (was_[wi].copy == l.copy)
                {
                    const Was w = was_[wi];
                    was_.erase(was_.begin() + (long)wi);
                    const bool add = w.kind == ListTransitions::Add;
                    if ((add || w.at != dest || w.cross != place) && transitions->has(w.kind))
                    {
                        const Vec2 from = add ? to : (across() ? Vec2(w.at, w.cross) : Vec2(w.cross, w.at));
                        transitions->start(it, w.kind, l.row, from, to, c.scale);
                    }
                    break;
                }
            if (first_population && transitions->has(ListTransitions::Populate))
                transitions->start(it, ListTransitions::Populate, l.row, to, to, c.scale);
            Vec2 shown = to;
            if (transitions->shown(it, to, shown))
            {
                at = (across() ? shown.x : shown.y) - pos_px;
                cr = scroll + (across() ? shown.y : shown.x);
            }
        }
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        l.at     = across() ? Rect{ vp.x + at, vp.y + cr, sz, s.h }
                            : Rect{ vp.x + cr, vp.y + at, masonry_ ? cell_cross_ : s.w, sz };
        l.placed = true;
        it->arrange_to(c, turned_row(l.at));
    }
    was_.clear();
    place_dying(c, pos_px);

    place_labels(c, pos_px);
    place_extras(c, pos_px);
    placed_once_ = true;

    const float total = content_end();
    if ((across() ? content_.w : content_.h) != total)
        bump_serial();   // what reads contentWidth or contentHeight hears it
    const float wide = grid_ ? std::max(cross, (float)cols_ * cell_cross_) : cross;
    content_.w = across() ? total : wide;
    content_.h = across() ? wide : total;
    if (content_width >= 0.0f)
        content_.w = content_width;
    if (content_height >= 0.0f)
        content_.h = content_height;
    placed_cw_ = content_width;
    placed_ch_ = content_height;
    placed_vp_ = viewport_;
    placed_layout_gen_ = layout_generation();
    placed_key_ = place_key();
    note_placed();

    check_end(pos, extent);
}

void ListView::check_end(float pos, float extent)
{
    if (end_reached_threshold < 0.0f || !on_end_reached)
        return;
    const bool near = content_end() - (pos + extent) <= end_reached_threshold;
    if (near && (!near_end_ || rows != fired_rows_))
    {
        fire_end_   = true;
        fired_rows_ = rows;
        want_next_frame();
    }
    near_end_ = near;
}

void ListView::measure_ahead(const Ctx& c, int upto, const Constraints& cell)
{
    // A placement measures at most this many rows it has no copy for; the rest
    // wait for the next one, counted as the average until then.
    int budget = 256;
    for (int r = 0; r < upto && r < rows && budget > 0; ++r)
    {
        if (sizes_[(size_t)r] >= 0.0f || live_index(r) >= 0)
            continue;
        void* copy = obtain(r, c);
        if (!copy)
            continue;
        --budget;
        if (delegate.item)
        {
            const Size s = delegate.item(copy)->measure(c, cell);
            set_size(r, std::max(across() ? s.w : s.h, 0.0f));
        }
        const int at = live_index(r);
        if (at >= 0 && !persisted(r))
            release((size_t)at, true);
    }
}

// The highlight, at the current row or on its way there.
void ListView::place_highlight(const Ctx& c, float pos)
{
    const Rect  vp    = viewport_;
    const float cross = across() ? vp.h : vp.w;
    auto put = [&](Item* it, float at, float size, float wide) {
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, turned(across() ? Rect{ vp.x + at, vp.y, size, wide }
                                       : Rect{ vp.x, vp.y + at, wide, size }));
    };
    if (highlight && current_ >= 0 && current_ < rows && highlight->laid_out())
    {
        const float target = row_start(current_);
        if (!hl_placed_ || !highlight_follows_current_item)
        {
            hl_pos_    = target;
            hl_placed_ = true;
        }
        Constraints hc;
        hc.max_w = across() ? kUnbounded : cross;
        hc.max_h = across() ? cross : kUnbounded;
        const Size  s     = highlight->measure(c, hc);
        const Item* row   = item_at_index(current_);
        const float row_along = row_size(current_);
        if (hl_size_ < 0.0f || !highlight_follows_current_item)
            hl_size_ = row_along;
        const float along = hl_size_;
        float wide = row ? (across() ? row->frame.h : row->frame.w) : (across() ? s.h : s.w);
        if (grid_)
        {
            wide = cell_cross_;
            highlight->resolve_mirror(pass_mirror_, pass_inherit_);
            const float at    = hl_pos_ - pos;
            const float place = cross_of(current_);
            highlight->arrange_to(c, turned(across() ? Rect{ vp.x + at, vp.y + place, along, wide }
                                                  : Rect{ vp.x + place, vp.y + at, wide, along }));
        }
        else
            put(highlight, hl_pos_ - pos, along, wide);
    }
}


// The header, the footer and the highlight, at the position the rows were just
// placed at.
void ListView::place_extras(const Ctx& c, float pos)
{
    const Rect  vp     = viewport_;
    const float extent = across() ? vp.w : vp.h;
    auto put = [&](Item* it, float at, float size, float wide) {
        const Rect r = across() ? Rect{ vp.x + at, vp.y, size, wide } : Rect{ vp.x, vp.y + at, wide, size };
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, turned(r));
        return r;
    };
    const float moved = pos - last_pos_;
    last_pos_ = pos;

    place_highlight(c, pos);

    head_at_ = foot_at_ = Rect{ 0.0f, 0.0f, -1.0f, -1.0f };
    if (header && header->laid_out())
    {
        const Size  s    = header->measured();
        const float size = across() ? s.w : s.h;
        const float wide = across() ? s.h : s.w;
        float at = margin_lead() - pos;
        if (header_positioning == Overlay)
            at = 0.0f;
        else if (header_positioning == PullBack)
        {
            pull_head_ = std::min(0.0f, std::max(-size, pull_head_ - moved));
            at         = std::max(margin_lead() - pos, pull_head_);
        }
        head_at_ = put(header, at, size, wide);
        header->parent = this;
        children.push_back(header);
    }
    if (footer && footer->laid_out())
    {
        const Size  s    = footer->measured();
        const float size = across() ? s.w : s.h;
        const float wide = across() ? s.h : s.w;
        const float end  = (rows > 0 ? row_start(rows) : lead_) - pos;
        float at = end;
        if (footer_positioning == Overlay)
            at = extent - size;
        else if (footer_positioning == PullBack)
        {
            pull_foot_ = std::max(0.0f, std::min(size, pull_foot_ + moved));
            at         = std::min(end, extent - size + pull_foot_);
        }
        foot_at_ = put(footer, at, size, wide);
        footer->parent = this;
        children.push_back(footer);
    }
}

namespace {

// How far a throw of `v` px per second would carry, in px, and how long it
// would last, in seconds: Android's curve, or the exponential decay for a
// view that has opted out of it with a friction of its own.
float fling_ahead(float v, float dp, float friction)
{
    if (v == 0.0f)
        return 0.0f;
    if (friction > 0.0f)
        return v / friction;
    if (fabsf(v) < fling::kMinVelocity * dp)
        return 0.0f;
    const float d = fling::distance(fabsf(v), dp);
    return v > 0.0f ? d : -d;
}

float fling_secs(float v, float dp, float friction)
{
    if (friction > 0.0f || fabsf(v) < fling::kMinVelocity * dp)
        return 0.25f;
    return std::min(fling::duration(fabsf(v), dp), 1.0f);
}

} // namespace

// A finger has just let go: where the content comes to rest, when the view
// snaps or enforces its highlight range.
void ListView::release_flick(const Ctx& c)
{
    const bool strict = highlight_range_mode == StrictlyEnforceRange;
    if ((snap_mode == NoSnap && !strict) || rows <= 0)
        return;
    const float extent = across() ? viewport_.w : viewport_.h;
    const float per_dp = c.scale > 0.0f ? c.scale : 1.0f;
    Motion&     m      = across() ? h_ : v_;
    const float v      = m.vel;
    int r = 0;
    if (snap_mode == SnapOneItem)
    {
        // In a grid the item is a line of cells: counted from the line's
        // first cell, a line on or back. A cell on or back stayed in the
        // line, and a flick back snapped to where it began (review 2026-11-05c).
        const float fast = 100.0f * per_dp;
        const int   line = grid_ && cols_ > 0 ? cols_ : 1;
        int         from = drag_row_ >= 0 ? drag_row_ : nearest_row(m.pos, extent);
        from             = (from / line) * line;
        r = v > fast ? from + line : (v < -fast ? from - line : nearest_row(m.pos, extent));
    }
    else
    {
        // Where the throw would have come to rest, so the row nearest that is
        // the one to settle on: the same curve the coast itself follows.
        r = nearest_row(m.pos + fling_ahead(v, per_dp, friction), extent);
    }
    r = r < 0 ? 0 : (r >= rows ? rows - 1 : r);
    if (grid_ && cols_ > 0)   // the current cell keeps its column, as place_content()'s
        r = std::min(rows - 1, (r / cols_) * cols_ + (current_ < 0 ? 0 : current_ % cols_));
    const float max = std::max(0.0f, content_end() - extent);
    float to = aligned(r, extent);
    to = to < 0.0f ? 0.0f : (to > max ? max : to);
    const float secs = fling_secs(v, per_dp, friction);
    glide(m, to, secs);
    if (strict)
        current_ = r;
}

void ListView::tick(const Ctx& c)
{
    DIL_TRACE("view tick");
    if (fire_end_)
    {
        fire_end_ = false;
        if (on_end_reached)
            on_end_reached(end_reached_ctx);
    }

    Motion& m = across() ? h_ : v_;
    if (m.dragging && !was_dragging_)
        drag_row_ = nearest_row(m.pos, across() ? viewport_.w : viewport_.h);
    if (!m.dragging && was_dragging_)
        release_flick(c);
    was_dragging_ = m.dragging;

    // Rows on their way, and copies waiting to go.
    const bool moving = transitions && transitions->advance(c.dt);

    // The rows changed, a position was asked for, the current row moved, or a
    // transition is playing, since the content was placed: placed again before
    // the frame is drawn.
    if (visible && (stale_ || copies_stale_ || pending_row_ >= 0 || (track_ && !m.gliding) || moving || !dying_.empty()) &&
        (viewport_.w > 0.0f || viewport_.h > 0.0f))
        replace_now(c);

    // The highlight on its way to the current row, a step a frame. The frame
    // that ends an idle spell -- a key pressed after two still seconds -- has
    // the whole spell for its dt, and taken whole it put the highlight on the
    // row at once instead of moving it there: a step is at most a 30 Hz
    // frame's (as a Flickable's, dil_flick.cpp kMaxStep).
    const float hl_dt = std::min(c.dt, 1.0f / 30.0f);
    if (highlight && highlight_follows_current_item && current_ >= 0 && current_ < rows && hl_placed_ &&
        current_ <= rows)
    {
        const float target = row_start(current_);
        if (hl_pos_ != target)
        {
            const float dist = fabsf(target - hl_pos_);
            float step = highlight_move_velocity * (c.scale > 0.0f ? c.scale : 1.0f) * hl_dt;
            if (highlight_move_duration >= 0)
                step = highlight_move_duration == 0
                     ? dist
                     : std::max(dist * hl_dt * 1000.0f / (float)highlight_move_duration * 3.0f, 0.5f);
            if (step >= dist || dist < 0.5f)
                hl_pos_ = target;
            else
                hl_pos_ += target > hl_pos_ ? step : -step;
            replace_now(c);
            want_next_frame();
        }
    }

    // ...and its length on the way to the current row's, as it resizes.
    if (highlight && highlight_follows_current_item && current_ >= 0 && current_ < rows && hl_size_ >= 0.0f)
    {
        const float target = row_size(current_);
        if (hl_size_ != target)
        {
            const float dist = fabsf(target - hl_size_);
            float step = highlight_resize_velocity * (c.scale > 0.0f ? c.scale : 1.0f) * hl_dt;
            if (highlight_resize_duration >= 0)
                step = highlight_resize_duration == 0
                     ? dist
                     : std::max(dist * hl_dt * 1000.0f / (float)highlight_resize_duration * 3.0f, 0.5f);
            if (step >= dist || dist < 0.5f)
                hl_size_ = target;
            else
                hl_size_ += target > hl_size_ ? step : -step;
            replace_now(c);
            want_next_frame();
        }
    }
    Flickable::tick(c);
}

// The rows measured so far are pixels of the old scale. Left as they were,
// the rows out of view kept their old heights until each came into view
// again, and the position -- brought along by the Flickable -- named another
// row among them (review 2026-11-14).
void ListView::scale_changed(float k)
{
    for (float& v : sizes_)
        if (v > 0.0f)
            v *= k;
    // ...and so is their sum, which the estimate for the rows not measured
    // yet is the average of: left alone, every such row kept the old scale's
    // height (review 2026-11-22b).
    known_sum_ *= k;
    tallest_   *= k;
    hl_pos_    *= k;
    if (hl_size_ > 0.0f)
        hl_size_ *= k;
    pull_head_ *= k;
    pull_foot_ *= k;
    last_pos_  *= k;
    window_pos_ *= k;
    if (measured_cross_ > 0.0f)
        measured_cross_ *= k;
    sizes_changed_ = true;
    fw_valid_      = false;
}

//-----------------------------------------------------------------------------
// GridView
//-----------------------------------------------------------------------------

GridView::GridView()
{
    grid_ = true;
}

void GridView::place_content(const Ctx& c)
{
    const float dp = c.scale > 0.0f ? c.scale : 1.0f;
    const float cw = cell_width >= 0.0f ? cell_width : 100.0f * dp;
    const float ch = cell_height >= 0.0f ? cell_height : 100.0f * dp;
    vertical    = flow == FlowLeftToRight;
    cell_main_  = vertical ? ch : cw;
    cell_cross_ = vertical ? cw : ch;
    fixed_size  = cell_main_;
    spacing     = 0.0f;
    const float cross = vertical ? viewport_.w : viewport_.h;
    // How many fit, said as a float first: a cell a thousandth of a pixel wide
    // (a cellWidth on its way up from 0) is more columns than an int holds, and
    // the cast of that is 1 on x86 and INT_MAX on ARM (review 2026-11-14).
    const float fit = cell_cross_ > 0.0f ? cross / cell_cross_ : 1.0f;
    cols_ = fit >= 1.0f ? (fit < 65536.0f ? (int)fit : 65536) : 1;
    ListView::place_content(c);
}

//-----------------------------------------------------------------------------
// MasonryView
//-----------------------------------------------------------------------------

MasonryView::MasonryView()
{
    masonry_ = true;
}

void MasonryView::place_content(const Ctx& c)
{
    vertical        = true;
    placed_columns_ = columns;
    placed_spacing_ = column_spacing;
    // Each row looks for the shortest column, so their number is kept to what
    // a screen can show (review 2026-11-14: `columns: 2147483647` never came back).
    cols_      = columns < 1 ? 1 : (columns < 1024 ? columns : 1024);
    cross_gap_ = column_spacing > 0.0f ? column_spacing : 0.0f;
    const float wide = viewport_.w - cross_gap_ * (float)(cols_ - 1);
    cell_cross_ = wide > 0.0f ? wide / (float)cols_ : 0.0f;
    ListView::place_content(c);
}

} // namespace dil
