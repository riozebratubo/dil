// DIL - PathView. See dil_pathview.h.

#include "dil/runtime/dil_pathview.h"
#if defined(DIL_HOOKS)
#include "dil/runtime/dil_reflect.h"   // counters(): what a placement cost
#endif
#include "dil/runtime/dil_fling.h"

#include <algorithm>
#include <cmath>

namespace dil {

namespace {

// A placement never makes more copies than this, whatever the path shows.
const int kMostCopies = 4096;

// The longest step a motion takes on its first frame, in seconds: a finger held
// still asks for no frames, so the frame its release arrives in has the whole
// hold for its dt.
const float kFirstStep = 1.0f / 30.0f;

// Into [0, n). What rounding leaves a hair under n is 0.
float wrapped(float v, float n)
{
    if (!(n > 0.0f))
        return 0.0f;
    float w = v - std::floor(v / n) * n;
    if (w >= n - 1e-4f || w < 0.0f)
        w = 0.0f;
    return w;
}

int wrapped_row(int row, int n)
{
    const int r = row % n;
    return r < 0 ? r + n : r;
}

float eased(float u)   // at both ends
{
    return u < 0.5f ? 2.0f * u * u : 1.0f - 2.0f * (1.0f - u) * (1.0f - u);
}

float distance(Vec2 a, Vec2 b)
{
    return std::hypot(b.x - a.x, b.y - a.y);
}

} // namespace

PathView::PathView()
{
    grip_.attach(*this);
    watch_placement(this);   // a finger turns the path between layouts
}

PathView::~PathView()
{
    unwatch_placement(this);
}

bool PathView::placement_stale() const
{
    return stale_ || copies_stale_;
}

//-----------------------------------------------------------------------------
// The path
//-----------------------------------------------------------------------------

float PathView::along(const Curve& c, float x)
{
    if (c.empty())
        return 0.0f;
    if (x <= c.front().x)
        return c.front().y;
    for (size_t i = 1; i < c.size(); ++i)
        if (x <= c[i].x)
        {
            const float span = c[i].x - c[i - 1].x;
            return span > 0.0f ? c[i - 1].y + (c[i].y - c[i - 1].y) * (x - c[i - 1].x) / span : c[i].y;
        }
    return c.back().y;
}

// The x where a curve whose y never falls reaches `y`.
float PathView::inverse(const Curve& c, float y)
{
    if (c.empty())
        return 0.0f;
    if (y <= c.front().y)
        return c.front().x;
    for (size_t i = 1; i < c.size(); ++i)
        if (y <= c[i].y)
        {
            const float span = c[i].y - c[i - 1].y;
            return span > 0.0f ? c[i - 1].x + (c[i].x - c[i - 1].x) * (y - c[i - 1].y) / span : c[i].x;
        }
    return c.back().x;
}

// Rebuilt when anything it was made from changed; says whether it was.
bool PathView::build_path(const Ctx& c)
{
    std::vector<PathStep*> steps;
    std::vector<Knot>      marks;
    if (path)
        for (const ViewPath::Entry& e : path->entries)
            if (e.step)
                steps.push_back(e.step);
            else
                marks.push_back({ (float)e.mark->attribute, e.mark->value });
    const float from_x = path ? path->start_x : 0.0f;
    const float from_y = path ? path->start_y : 0.0f;
    const int   names = path ? path->attribute_count : 0;

    bool same = built_scale_ == c.scale && built_x_ == from_x && built_y_ == from_y && built_steps_.size() == steps.size() &&
                built_marks_.size() == marks.size() && (int)values_.size() == names;
    for (size_t i = 0; same && i < steps.size(); ++i)
        same = same_path_step(*steps[i], built_steps_[i]);
    for (size_t i = 0; same && i < marks.size(); ++i)
        same = marks[i].x == built_marks_[i].x && marks[i].y == built_marks_[i].y;
    if (same)
        return false;

    built_scale_ = c.scale;
    built_x_     = from_x;
    built_y_     = from_y;
    built_marks_ = marks;
    built_steps_.clear();
    for (const PathStep* s : steps)
        built_steps_.push_back(*s);
    ++path_gen_;

    Path flat;
    flat.set_tolerance(0.25f);
    if (path)
        flat.move_to(Vec2(from_x, from_y));

    // The points of every contour in order, and how far along each is: a
    // contour that closes comes back to its first point, and the jump to the
    // next one adds nothing.
    const auto measure = [this, &flat] {
        pts_.clear();
        lens_.clear();
        float len = 0.0f;
        for (int ci = 0; ci < flat.contour_count(); ++ci)
        {
            const Vec2* p = flat.contour(ci);
            const int   n = flat.contour_size(ci);
            const int   m = n + (flat.contour_closed(ci) && n > 1 ? 1 : 0);
            for (int i = 0; i < m; ++i)
            {
                const Vec2 q = p[i % n];
                if (i > 0)
                    len += distance(pts_.back(), q);
                pts_.push_back(q);
                lens_.push_back(len);
            }
        }
        return len;
    };

    // Each mark stands where the elements written before it end.
    std::vector<Curve> set((size_t)std::max(names, 0));
    Curve              percents;
    float              here = 0.0f;
    size_t             step = 0;
    if (path)
        for (const ViewPath::Entry& e : path->entries)
        {
            if (e.step)
            {
                const PathStep* next = step + 1 < steps.size() ? steps[step + 1] : nullptr;
                add_path_step(flat, *e.step, c.scale, Vec2(0.0f, 0.0f), next);
                here = measure();
                ++step;
            }
            else if (e.mark->attribute < 0)
                percents.push_back({ e.mark->value, here });
            else if (e.mark->attribute < names)
                set[(size_t)e.mark->attribute].push_back({ here, e.mark->value });
        }
    length_ = measure();
    closed_ = length_ > 0.0f && distance(pts_.front(), pts_.back()) < 0.01f;

    values_.assign(set.size(), Curve());
    for (size_t k = 0; k < set.size(); ++k)
    {
        const bool  written = !set[k].empty() && set[k].front().x <= 0.0f;
        const float first   = written ? set[k].front().y : 0.0f;
        Curve&      out     = values_[k];
        if (!written)
            out.push_back({ 0.0f, 0.0f });
        out.insert(out.end(), set[k].begin(), set[k].end());
        if (out.back().x < length_)
            out.push_back({ length_, first });
    }

    spread_.assign(1, Knot{ 0.0f, 0.0f });
    for (const Knot& p : percents)
        spread_.push_back({ std::min(std::max(p.x, spread_.back().x), 1.0f), p.y });
    if (spread_.back().x < 1.0f)
        spread_.push_back({ 1.0f, length_ });
    return true;
}

Vec2 PathView::point_at_length(float len) const
{
    if (pts_.empty())
        return Vec2(0.0f, 0.0f);
    const size_t i = (size_t)(std::lower_bound(lens_.begin(), lens_.end(), len) - lens_.begin());
    if (i == 0)
        return pts_.front();
    if (i >= pts_.size())
        return pts_.back();
    const float span = lens_[i] - lens_[i - 1];
    const float u    = span > 0.0f ? (len - lens_[i - 1]) / span : 1.0f;
    return Vec2(pts_[i - 1].x + (pts_[i].x - pts_[i - 1].x) * u, pts_[i - 1].y + (pts_[i].y - pts_[i - 1].y) * u);
}

Vec2 PathView::point_at(float percent) const
{
    return point_at_length(along(spread_, percent));
}

float PathView::attribute_at(int k, float percent) const
{
    if (k < 0 || (size_t)k >= values_.size())
        return 0.0f;
    return along(values_[(size_t)k], along(spread_, percent));
}

// The share of the rows at the path's point nearest `p`, and how far off it is.
float PathView::nearest(Vec2 p, float* dist) const
{
    float best = -1.0f, at = 0.0f;
    for (size_t i = 1; i < pts_.size(); ++i)
    {
        const float span = lens_[i] - lens_[i - 1];
        if (!(span > 0.0f))
            continue;
        const Vec2  a = pts_[i - 1];
        const float dx = pts_[i].x - a.x, dy = pts_[i].y - a.y;
        const float u = std::min(std::max(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.0f), 1.0f);
        const float d = distance(p, Vec2(a.x + dx * u, a.y + dy * u));
        if (best < 0.0f || d < best)
        {
            best = d;
            at   = lens_[i - 1] + span * u;
        }
    }
    if (dist)
        *dist = best < 0.0f ? kUnbounded : best;
    return inverse(spread_, at);
}

// px of path for a whole share of the rows, about `percent`.
float PathView::px_per_share(float percent) const
{
    for (size_t i = 1; i < spread_.size(); ++i)
        if (percent <= spread_[i].x && spread_[i].x > spread_[i - 1].x)
        {
            const float k = (spread_[i].y - spread_[i - 1].y) / (spread_[i].x - spread_[i - 1].x);
            return k > 0.0f ? k : length_;
        }
    return length_;
}

// Which way the path goes there, a unit long.
Vec2 PathView::tangent(float percent) const
{
    const float len = along(spread_, percent);
    const Vec2  a   = point_at_length(std::max(len - 1.0f, 0.0f));
    const Vec2  b   = point_at_length(std::min(len + 1.0f, length_));
    const float d   = distance(a, b);
    return d > 0.0f ? Vec2((b.x - a.x) / d, (b.y - a.y) / d) : Vec2(1.0f, 0.0f);
}

//-----------------------------------------------------------------------------
// Where the rows are
//-----------------------------------------------------------------------------

int PathView::shown() const
{
    return path_item_count < 0 ? rows : std::min(path_item_count, rows);
}

bool PathView::have_range() const
{
    return preferred_highlight_begin <= preferred_highlight_end &&
           (highlight_range_mode != NoHighlightRange || snap_mode != NoSnap);
}

bool PathView::strict() const
{
    return highlight_range_mode == StrictlyEnforceRange && have_range();
}

float PathView::begin_share() const
{
    return have_range() ? preferred_highlight_begin : 0.0f;
}

// How many rows' places along from the path's start row `row` is, in [0, rows).
float PathView::slot(int row) const
{
    const float n = (float)rows;
    return wrapped(wrapped((float)row + offset_, n) + begin_share() * (float)shown(), n);
}

int PathView::row_at_start() const
{
    return rows > 0 ? wrapped_row((int)std::floor((float)rows - offset_ + 0.5f), rows) : -1;
}

void PathView::put_offset(float v)
{
    const float was = offset_;
    offset_ = wrapped(v, (float)rows);
    if (strict() && !to_current_)
        current_ = row_at_start();
    if (offset_ != was)
    {
        stale_ = true;
        want_next_frame();
    }
}

void PathView::set_offset(float v)
{
    stop_motion();
    if (!counted_)
    {
        offset_         = v;
        offset_written_ = true;
        return;
    }
    put_offset(v);
}

void PathView::stop_motion()
{
    motion_.kind = Motion::Still;
    to_current_  = false;
}

// Eases the offset to `offset`, the way movement_direction says; `tie` picks a
// way when the two are as long. At once when there is nothing to see of it.
void PathView::glide_to(float offset, int tie)
{
    const float n  = (float)rows;
    float       by = wrapped(offset - offset_, n);
    if (by > 0.0f)
    {
        const bool down = movement_direction == Positive ||
                          (movement_direction == Shortest && (by > n * 0.5f || (by == n * 0.5f && tie < 0)));
        if (down)
            by -= n;
    }
    const float px = shown() > 0 ? std::fabs(by) / (float)shown() * length_ : 0.0f;
    if (highlight_move_duration <= 0 || px < 0.5f)
    {
        motion_.kind = Motion::Still;
        put_offset(offset);
        to_current_ = false;
        return;
    }
    motion_      = Motion();
    motion_.kind = Motion::Glide;
    motion_.from = offset_;
    motion_.by   = by;
    motion_.dur  = (float)highlight_move_duration * 0.001f;
    want_next_frame();
}

// No range is enforced and the current row changed from `was`: brought back
// into the preferred range (ApplyRange), or onto the path when not every row is
// on it. A row that went forward stops at the far end of that, one that went
// back, or the long way round, at the near end.
void PathView::bring_in(int was)
{
    float low, high;
    if (highlight_range_mode == ApplyRange && have_range())
    {
        low  = preferred_highlight_begin;
        high = preferred_highlight_end;
    }
    else if (highlight_range_mode == NoHighlightRange && shown() < rows)
    {
        low  = 0.0f;
        high = 1.0f;
    }
    else
        return;
    const int S = shown();
    if (S <= 0 || current_ < 0)
        return;
    const float at = slot(current_) / (float)S;
    if (at >= low - 1e-4f && at <= high + 1e-4f)
        return;
    const bool forward = was >= 0 && wrapped_row(current_ - was, rows) <= rows / 2;
    const float to     = forward ? high : low;
    glide_to((to - begin_share()) * (float)S - (float)current_, -1);
}

void PathView::set_current_index(int row)
{
    if (!counted_ || rows <= 0)
    {
        pending_current_ = row;
        if (!counted_)
            current_ = row;
        return;
    }
    row = wrapped_row(row, rows);
    if (row == current_)
        return;
    const int was = current_;
    stop_motion();
    current_ = row;
    stale_   = true;
    want_next_frame();
    if (strict())
    {
        to_current_ = true;
        // Two rows are as far either way: the way the index went.
        glide_to((float)-row, wrapped_row(row - was, rows) == 1 ? -1 : 1);
    }
    else
        bring_in(was);
}

void PathView::increment_current_index()
{
    if (rows > 0)
        set_current_index(current_ + 1);
}

void PathView::decrement_current_index()
{
    if (rows > 0)
        set_current_index(current_ - 1);
}

// At rest between two places: onto the nearest, when rows rest on places.
void PathView::settle()
{
    if (!rests_on_rows() || rows <= 0)
        return;
    const float to = std::floor(offset_ + 0.5f);
    if (std::fabs(to - offset_) > 1e-4f)
        glide_to(to, 1);
}

// Thrown along the path at `speed` px/s, forwards or back. As far as Android's
// fling curve carries it; slowing evenly, so it can end exactly on a row.
void PathView::throw_by(const Ctx& c, float speed, float percent)
{
    const float dp       = c.scale > 0.0f ? c.scale : 1.0f;
    const float way      = speed < 0.0f ? -1.0f : 1.0f;
    const float px_a_row = px_per_share(percent) / (float)std::max(shown(), 1);
    if (!(px_a_row > 0.0f))
        return;
    const float fast = std::fabs(speed);
    const float next = way > 0.0f ? std::floor(offset_ + 1e-3f) + 1.0f : std::ceil(offset_ - 1e-3f) - 1.0f;
    float       to   = offset_ + way * fling::distance(fast, dp) / px_a_row;
    if (snap_mode == SnapOneItem)
        to = next;
    else if (rests_on_rows())
    {
        to = std::floor(to + 0.5f);
        if (way * (to - next) < 0.0f)
            to = next;
    }
    motion_      = Motion();
    motion_.kind = Motion::Throw;
    motion_.from = offset_;
    motion_.by   = to - offset_;
    // Leaving at the finger's speed, unless that would crawl on for longer than
    // a fling lasts.
    motion_.dur = std::min(2.0f * std::fabs(motion_.by) * px_a_row / fast,
                           std::max(fling::duration(fast, dp), 0.25f));
    want_next_frame();
}

void PathView::step_motion(const Ctx& c)
{
    if (motion_.kind == Motion::Still)
        return;
    Motion& m = motion_;
    if (!m.clocked)
    {
        m.t       = std::min(c.dt, kFirstStep);
        m.clock   = c.time - m.t;
        m.clocked = true;
    }
    else if (c.time > m.clock + m.t)
        m.t = (float)(c.time - m.clock);
    else
    {
        m.t += c.dt;   // a clock that does not move
        m.clock = c.time - m.t;
    }
    const float u    = m.dur > 0.0f ? std::min(m.t / m.dur, 1.0f) : 1.0f;
    const float part = m.kind == Motion::Glide ? eased(u) : 1.0f - (1.0f - u) * (1.0f - u);
    put_offset(m.from + m.by * part);
    if (u >= 1.0f)
    {
        stop_motion();
        if (strict())
            current_ = row_at_start();
    }
    else
        want_next_frame();
}

void PathView::position_view_at_index(int row, int mode)
{
    if (!counted_)
    {
        wanted_position_row_  = row;
        wanted_position_mode_ = mode;
        return;
    }
    const int S = shown();
    if (row < 0 || row >= rows || S <= 0)
        return;
    stop_motion();
    // The offset that puts `row` at the k-th of the places shown.
    const auto at_place = [this, row, S](int k) {
        return (float)k - std::floor(begin_share() * (float)S) - (float)row;
    };
    float to;
    switch (mode)
    {
    case Beginning: to = at_place(0); break;
    case Center:    to = at_place(S / 2); break;
    case End:       to = at_place(S - 1); break;
    case SnapPosition: to = (float)-row; break;
    default:
    {
        if (S >= rows || slot(row) < (float)S)
            return;
        const float n     = (float)rows;
        const auto  short_way = [this, n](float offset) {
            const float by = wrapped(offset - offset_, n);
            return std::min(by, n - by);
        };
        const float first = at_place(0), last = at_place(S - 1);
        to = short_way(first) <= short_way(last) ? first : last;
        break;
    }
    }
    put_offset(to);
}

//-----------------------------------------------------------------------------
// Copies
//-----------------------------------------------------------------------------

int PathView::live_index(int row) const
{
    const auto it = std::lower_bound(live_.begin(), live_.end(), row,
                                     [](const Live& l, int r) { return l.row < r; });
    return it != live_.end() && it->row == row ? (int)(it - live_.begin()) : -1;
}

Item* PathView::item_of(const Live& l) const
{
    return delegate.item ? delegate.item(l.copy) : nullptr;
}

void* PathView::make_copy(int row, const Ctx& c)
{
    void* const copy = delegate.make ? delegate.make(delegate.scope, row, &c) : nullptr;
    if (copy)
    {
        const auto at = std::lower_bound(live_.begin(), live_.end(), row,
                                         [](const Live& l, int r) { return l.row < r; });
        live_.insert(at, Live{ row, copy, -1.0f });
    }
    return copy;
}

void* PathView::keep_copy(int row, const Ctx& c)
{
    if (row < 0 || row >= rows)
        return nullptr;
    if (void* have = copy_at(row))
        return have;
    void* const copy = make_copy(row, c);
    stale_ = true;   // placed with the others in the next tick
    want_next_frame();
    return copy;
}

void PathView::release(size_t at)
{
    const Live l = live_[at];
    live_.erase(live_.begin() + (long)at);
    if (Item* const it = item_of(l))
        for (size_t i = children.size(); i-- > 0;)
            if (children[i] == it)
            {
                repaint(this);
                children.erase(children.begin() + (long)i);
            }
    if (delegate.drop)
        delegate.drop(delegate.scope, l.copy);
}

void* PathView::copy_at(int row) const
{
    const int i = live_index(row);
    return i < 0 ? nullptr : live_[(size_t)i].copy;
}

Item* PathView::item_at_index(int row) const
{
    const int i = live_index(row);
    return i < 0 ? nullptr : item_of(live_[(size_t)i]);
}

int PathView::index_at(float px, float py) const
{
    const Vec2 p(frame.x + px, frame.y + py);
    int        row = -1;
    float      top = 0.0f;
    for (const Live& l : live_)
    {
        const Item* const it = item_of(l);
        if (it && l.at >= 0.0f && l.at < 1.0f && it->frame.contains(p) && (row < 0 || it->z >= top))
        {
            row = l.row;
            top = it->z;
        }
    }
    return row;
}

bool PathView::on_path(int row) const
{
    return row >= 0 && row < rows && shown() > 0 && slot(row) < (float)shown();
}

float PathView::attribute(int row, int k) const
{
    return on_path(row) ? attribute_at(k, slot(row) / (float)shown()) : 0.0f;
}

//-----------------------------------------------------------------------------
// The model
//-----------------------------------------------------------------------------

// Every copy dropped and the rows counted again.
void PathView::restart(int now)
{
    while (!live_.empty())
        release(live_.size() - 1);
    const bool first = !counted_;
    stop_motion();
    counted_ = true;
    rows     = std::max(now, 0);
    stale_   = true;
    retell_  = true;
    want_next_frame();
    if (rows == 0)
    {
        current_ = -1;
        offset_  = 0.0f;
        return;
    }
    const bool written = pending_current_ >= 0;
    if (written)
        current_ = wrapped_row(pending_current_, rows);
    else
        current_ = current_ < 0 ? 0 : std::min(current_, rows - 1);
    pending_current_ = -1;
    if (strict() && !(first && offset_written_))
        offset_ = wrapped((float)-current_, (float)rows);
    else
        offset_ = wrapped(offset_, (float)rows);
    if (strict())
        current_ = row_at_start();
    else if (written && shown() > 0)
    {
        bring_in(0);
        if (motion_.kind == Motion::Glide)
        {
            const float to = motion_.from + motion_.by;
            stop_motion();
            offset_ = wrapped(to, (float)rows);
        }
    }
    if (first && wanted_position_row_ >= 0)
        position_view_at_index(wanted_position_row_, wanted_position_mode_);
    wanted_position_row_ = -1;
}

void PathView::set_count(int now)
{
    now = std::max(now, 0);
    if (!counted_ || rows == 0 || now == 0)
    {
        if (!counted_ || now != rows)
            restart(now);
        return;
    }
    if (now == rows)
        return;
    ModelOp op;
    op.kind  = now > rows ? ModelOp::Insert : ModelOp::Remove;
    op.first = std::min(now, rows);
    op.last  = std::max(now, rows) - 1;
    model_ops(&op, 1, now);
}

// Where the offset is after the model changed: a motion under way goes on from
// there.
void PathView::move_by_model(float offset)
{
    motion_.from += offset - offset_;
    offset_ = offset;
}

void PathView::model_ops(const ModelOp* ops, size_t n, int now)
{
    if (!counted_ || rows == 0 || now <= 0)
    {
        restart(now);
        return;
    }
    bool moved = false;
    for (size_t i = 0; i < n; ++i)
        moved = moved || ops[i].kind != ModelOp::Change;
    if (!moved)
    {
        for (size_t i = 0; i < n; ++i)
            for (const Live& l : live_)
                if (l.row >= ops[i].first && l.row <= ops[i].last && delegate.changed)
                    delegate.changed(l.copy, ops[i].fields);
        copies_stale_ = true;
        want_next_frame();
        return;
    }

    // The row whose place is to stay: the current one, or, when it does not
    // show, the one at the path's start. `from_place` is how far from that
    // start it is, the short way.
    int       count  = rows;
    int       anchor = on_path(current_) ? current_ : row_at_start();
    float     from_place = wrapped((float)anchor + offset_, (float)rows);
    if (from_place > (float)rows * 0.5f)
        from_place -= (float)rows;
    int current = current_;

    const auto renumber = [this](Live& l, int row) {
        if (l.row != row)
        {
            l.row = row;
            if (delegate.index)
                delegate.index(l.copy, row);
        }
    };

    for (size_t o = 0; o < n; ++o)
    {
        const ModelOp& op = ops[o];
        const int      k  = op.last - op.first + 1;
        switch (op.kind)
        {
        case ModelOp::Insert:
        {
            if (op.first < 0 || op.first > count || k <= 0)
                return restart(now);
            const auto after = [&op, k](int r) { return r >= op.first ? r + k : r; };
            for (size_t i = live_.size(); i-- > 0;)
                renumber(live_[i], after(live_[i].row));
            anchor  = after(anchor);
            current = after(current);
            count += k;
            break;
        }
        case ModelOp::Remove:
        {
            if (op.first < 0 || op.last >= count || k <= 0)
                return restart(now);
            for (size_t i = live_.size(); i-- > 0;)
                if (live_[i].row >= op.first && live_[i].row <= op.last)
                    release(i);
            for (Live& l : live_)
                if (l.row > op.last)
                    renumber(l, l.row - k);
            count -= k;
            // A removed row's place is the row's that takes its number.
            const auto after = [&op, k, count](int r) {
                if (r > op.last)
                    return r - k;
                return r >= op.first ? std::max(std::min(op.first, count - 1), 0) : r;
            };
            anchor  = after(anchor);
            current = after(current);
            break;
        }
        case ModelOp::Move:
        {
            if (op.first < 0 || op.last >= count || k <= 0 || op.to < 0 || op.to + k > count)
                return restart(now);
            const auto after = [&op, k](int r) {
                if (r >= op.first && r <= op.last)
                    return op.to + (r - op.first);
                if (r > op.last)
                    r -= k;
                return r >= op.to ? r + k : r;
            };
            for (Live& l : live_)
                renumber(l, after(l.row));
            std::sort(live_.begin(), live_.end(), [](const Live& a, const Live& b) { return a.row < b.row; });
            anchor  = after(anchor);
            current = after(current);
            break;
        }
        case ModelOp::Change:
            for (const Live& l : live_)
                if (l.row >= op.first && l.row <= op.last && delegate.changed)
                    delegate.changed(l.copy, op.fields);
            break;
        default:
            return restart(now);
        }
    }
    if (count != now || count <= 0)
        return restart(now);

    rows     = count;
    current_ = current;
    if (strict() && motion_.kind == Motion::Still && !dragging_)
        move_by_model(wrapped((float)-current_, (float)rows));
    else
        move_by_model(wrapped(from_place - (float)anchor, (float)rows));
    stale_  = true;
    retell_ = true;
    want_next_frame();
}

//-----------------------------------------------------------------------------
// Placing, ticking
//-----------------------------------------------------------------------------

// A copy's item at its own size, centred on its point.
void PathView::centre(const Ctx& c, Item* it, float percent) const
{
    const Size s = it->measure(c, Constraints{});
    const Vec2 p = point_at(percent);
    it->arrange_to(c, Rect{ frame.x + p.x - s.w * 0.5f, frame.y + p.y - s.h * 0.5f, s.w, s.h });
}

PathView::Basis PathView::basis() const
{
    Basis b;
    b.frame   = frame;
    b.offset  = offset_;
    b.highlight = hl_at_;
    b.begin   = preferred_highlight_begin;
    b.end     = preferred_highlight_end;
    b.rows    = rows;
    b.current = current_;
    b.items   = path_item_count;
    b.cache   = cache_item_count;
    b.range   = highlight_range_mode;
    b.snap    = snap_mode;
    b.layout  = layout_generation();
    b.path    = path_gen_;
    b.mirror  = pass_mirror_;
    b.inherit = pass_inherit_;
    return b;
}

// Placed again with nothing the placement depends on changed: only the copies
// whose content changed are arranged, each on its own point, where a new size
// moves nothing else. False when everything is wanted.
bool PathView::touch_up(const Ctx& c)
{
    const bool own = take_relayout_self();   // asked every time: a full placement clears it as well
    if (own || !placed_once_ || stale_ || retell_ || !incremental_layout())
        return false;
    if (build_path(c))
    {
        retell_ = true;   // place() finds it built already
        return false;
    }
    const Basis now = basis(), &was = placed_;
    if (!(now.frame == was.frame) || now.offset != was.offset || now.highlight != was.highlight ||
        now.begin != was.begin || now.end != was.end || now.rows != was.rows || now.current != was.current ||
        now.items != was.items || now.cache != was.cache || now.range != was.range || now.snap != was.snap ||
        now.layout != was.layout || now.path != was.path || now.mirror != was.mirror || now.inherit != was.inherit)
        return false;
    for (const Live& l : live_)
        if (Item* const it = item_of(l))
            if (l.at >= 0.0f && l.at < 1.0f && it->layout_marked())
            {
                it->resolve_mirror(pass_mirror_, pass_inherit_);
                centre(c, it, l.at);
            }
    copies_stale_ = false;
#if defined(DIL_HOOKS)
    ++counters().view_touch_ups;
#endif
    return true;
}

void PathView::place_or_touch_up(const Ctx& c)
{
    if (!touch_up(c))
        place(c);
}

void PathView::place(const Ctx& c)
{
    if (!counted_)
        restart(delegate.count ? delegate.count(delegate.scope) : 0);
#if defined(DIL_HOOKS)
    ++counters().view_places;
#endif
    take_relayout_self();
    const bool path_changed = build_path(c);
    stale_        = false;
    copies_stale_ = false;
    placed_once_  = true;
    const bool retell = retell_ || path_changed || current_ != placed_.current;
    retell_ = false;
    ChildrenWatch watch(this, children);   // copies made and let go: drawn anew

    // The rows wanted: those on the path, and the cache's, half before its
    // start and half past its end.
    const int        S = shown();
    std::vector<int> wanted;
    if (S > 0)
    {
        const int   cache  = std::max(cache_item_count, 0);
        const int   before = (cache + 1) / 2;
        const float shift  = offset_ + begin_share() * (float)S;
        const float whole  = std::floor(shift + 1e-4f);
        const float part   = shift - whole;
        const int   total  = std::min(std::min(rows, S + cache), kMostCopies);
        for (int j = -before; (int)wanted.size() < total && j < -before + rows; ++j)
            if ((float)j + part < (float)(S + cache - before) - 1e-4f)
                wanted.push_back(wrapped_row(j - (int)whole, rows));
        std::sort(wanted.begin(), wanted.end());
    }
    for (size_t i = live_.size(); i-- > 0;)
        if (!std::binary_search(wanted.begin(), wanted.end(), live_[i].row) &&
            !(delegate.persisted && delegate.persisted(delegate.scope, live_[i].row)))
            release(i);
    for (const int row : wanted)
        if (live_index(row) < 0)
            make_copy(row, c);

    // The highlight: at the range's start when it is enforced, else on its way
    // to the current row.
    if (current_ != hl_row_)
    {
        hl_t_    = hl_row_ < 0 || highlight_move_duration <= 0 ? 1.0f : 0.0f;
        hl_from_ = hl_at_;
        hl_row_  = current_;
        if (hl_t_ < 1.0f)
            want_next_frame();
    }
    const bool lit = highlight && current_ >= 0 && S > 0;
    if (lit)
    {
        if (strict())
            hl_at_ = begin_share();
        else
        {
            const float to = slot(current_) / (float)S;
            hl_at_ = hl_t_ >= 1.0f ? to : hl_from_ + (to - hl_from_) * eased(hl_t_);
        }
    }

    children.clear();
    if (lit)
    {
        highlight->parent = this;
        children.push_back(highlight);
        highlight->resolve_mirror(pass_mirror_, pass_inherit_);
        centre(c, highlight, hl_at_);
    }
    for (size_t i = 0; i < live_.size(); ++i)
    {
        const float at = S > 0 ? slot(live_[i].row) / (float)S : 1.0f;
        const bool  tell = retell || at != live_[i].at;
        live_[i].at = at;
        const Live  l = live_[i];
        Item* const it = item_of(l);
        if (!it)
            continue;
        it->parent = this;
        if (tell && delegate.placed)
            delegate.placed(l.copy, &c);
        if (at < 1.0f)
        {
            children.push_back(it);
            it->resolve_mirror(pass_mirror_, pass_inherit_);
            centre(c, it, at);
        }
    }
    placed_ = basis();
}

void PathView::arrange(const Ctx& c, Rect final_rect)
{
    frame = final_rect;
    place_or_touch_up(c);
}

void PathView::tick(const Ctx& c)
{
    if (!counted_ && delegate.count)
        restart(delegate.count(delegate.scope));
    step_motion(c);

    // An unenforced highlight's way to the current row (place() sets it off),
    // no further in a frame than at 30 Hz: the frame after an idle spell has
    // the whole spell for its dt.
    if (hl_t_ < 1.0f)
    {
        hl_t_ = std::min(hl_t_ + std::min(c.dt, kFirstStep) * 1000.0f / (float)std::max(highlight_move_duration, 1),
                         1.0f);
        if (highlight && !strict())
        {
            stale_ = true;
            want_next_frame();
        }
    }

    ItemContainer::tick(c);
    if ((stale_ || copies_stale_) && placed_once_)
        place_or_touch_up(c);
}

void PathView::paint(const Ctx& c)
{
    // Rows changed after this frame's tick: placed now, so nothing is painted
    // where it was.
    if (visible && (stale_ || copies_stale_) && placed_once_)
        place_or_touch_up(c);
    ItemContainer::paint(c);
}

//-----------------------------------------------------------------------------
// The finger
//-----------------------------------------------------------------------------

PathView::Grip::Grip(PathView& v) : PointerHandler(Kind::Flick), v_(v)
{
    filters   = true;
    item_like = true;
}

Vec2 PathView::Grip::local(Vec2 screen) const
{
    const Vec2 p = v_.to_local(screen);
    return Vec2(p.x - v_.frame.x, p.y - v_.frame.y);
}

void PathView::Grip::handle_press(const Ctx& c, EventPoint& p)
{
    if (point_ >= 0 || !v_.interactive || v_.rows <= 0 || v_.length_ <= 0.0f)
        return;
    const Vec2  at      = local(p.pos);
    float       off     = kUnbounded;
    const float share   = v_.nearest(at, &off);
    const bool  caught  = v_.flicking();
    if (!caught && v_.index_at(at.x, at.y) < 0 && !(off <= v_.drag_margin))
        return;
    point_ = p.id;
    start_ = at;
    last_  = share;
    v_.stop_motion();
    if (v_.strict())
        v_.current_ = v_.row_at_start();
    // A press that catches a throw is the view's, not the row's under it.
    if (caught && grab_exclusive(c, p))
        v_.dragging_ = true;
    else
        grab_passive(p);
}

void PathView::Grip::handle_move(const Ctx& c, EventPoint& p)
{
    if (p.id != point_)
        return;
    const Vec2 at = local(p.pos);
    if (!v_.dragging_)
    {
        const float dx = at.x - start_.x, dy = at.y - start_.y;
        if (std::hypot(dx, dy) <= drag_threshold(c))
            return;
        // Mostly along the path, or it is someone else's: a list round it.
        const Vec2 way = v_.tangent(v_.nearest(start_, nullptr));
        if (std::fabs(dx * way.x + dy * way.y) < std::fabs(dx * way.y - dy * way.x))
            return;
        if (!grab_exclusive(c, p))
            return;
        v_.stop_motion();
        v_.dragging_ = true;
        last_        = v_.nearest(at, nullptr);
        return;
    }
    if (p.exclusive != this)
        return;
    const float now = v_.nearest(at, nullptr);
    float       by  = now - last_;
    if (v_.closed_)
        by -= std::floor(by + 0.5f);
    last_ = now;
    v_.put_offset(v_.offset_ + by * (float)v_.shown());
}

void PathView::Grip::handle_release(const Ctx& c, EventPoint& p)
{
    if (p.id != point_)
        return;
    point_ = -1;
    if (!v_.dragging_ || p.exclusive != this)
    {
        v_.dragging_ = false;
        // A tap that made a row current has set the view going already.
        if (v_.motion_.kind == Motion::Still)
            v_.settle();
        return;
    }
    v_.dragging_ = false;
    const Vec2  a = local(p.pos);
    const Vec2  b = local(Vec2(p.pos.x + p.velocity.x, p.pos.y + p.velocity.y));
    const Vec2  way = v_.tangent(last_);
    float       speed = (b.x - a.x) * way.x + (b.y - a.y) * way.y;
    const float dp = c.scale > 0.0f ? c.scale : 1.0f;
    const float most = v_.maximum_flick_velocity * dp;
    speed = std::min(std::max(speed, -most), most);
    if (std::fabs(speed) > fling::kMinVelocity * dp)
        v_.throw_by(c, speed, last_);
    else
        v_.settle();
}

void PathView::Grip::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id != point_)
        return;
    point_       = -1;
    v_.dragging_ = false;
    v_.settle();
}

bool PathView::Grip::approves_takeover(const PointerHandler&) const
{
    return !v_.dragging_;
}

} // namespace dil
