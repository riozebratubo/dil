// DIL models: the notices, and the queue a repeated block follows a model
// through. See dil_model.h.

#include "dil/runtime/dil_model.h"

#include "dil/runtime/dil.h"

#include <algorithm>

namespace dil {

//-----------------------------------------------------------------------------
// ModelBase
//-----------------------------------------------------------------------------

ModelBase::~ModelBase()
{
    // A copy, since a listener told the model is gone stops listening.
    const std::vector<ModelListener*> ls = listeners_;
    listeners_.clear();
    for (ModelListener* l : ls)
        l->model_gone(this);
}

void ModelBase::listen(ModelListener* l)
{
    for (ModelListener* x : listeners_)
        if (x == l)
            return;
    listeners_.push_back(l);
}

void ModelBase::unlisten(ModelListener* l)
{
    for (size_t i = listeners_.size(); i-- > 0;)
        if (listeners_[i] == l)
            listeners_.erase(listeners_.begin() + (long)i);
}

// A listener may make others stop or start listening from its notice: dyn's
// repeat over a list builds a row whose own repeat listens to the same list,
// and lets go of last time's rows, which stop listening. Walked in place, one
// that went shifted the rest down -- the next was told twice, and a slot past
// the shrunken end was called -- and one that came could move the vector out
// from under the walk (review 2026-11-05c). Now the walk is over a copy, and a
// listener that went before its turn is not told; one that came is told from
// the next notice on, having been made against the model as it is now.
template <class F>
void ModelBase::tell(F f)
{
    if (listeners_.size() == 1)
    {
        f(listeners_[0]);   // the usual case: nothing to walk
        return;
    }
    // The copy on the stack for the few a model usually has: a vector's was an
    // allocation a notice.
    constexpr size_t kOnStack = 16;
    ModelListener*   few[kOnStack];
    std::vector<ModelListener*> many;
    const size_t n = listeners_.size();
    if (n > kOnStack)
        many = listeners_;
    else
        std::copy(listeners_.begin(), listeners_.end(), few);
    ModelListener* const* const ls = n > kOnStack ? many.data() : few;
    for (size_t i = 0; i < n; ++i)
        if (std::find(listeners_.begin(), listeners_.end(), ls[i]) != listeners_.end())
            f(ls[i]);
}

void ModelBase::inserted(int first, int last)
{
    if (last < first)
        return;
    ++revision_;
    tell([&](ModelListener* l) { l->model_inserted(first, last); });
}

void ModelBase::removed(int first, int last)
{
    if (last < first)
        return;
    ++revision_;
    tell([&](ModelListener* l) { l->model_removed(first, last); });
}

void ModelBase::moved(int first, int last, int to)
{
    if (last < first || to == first)
        return;
    ++revision_;
    tell([&](ModelListener* l) { l->model_moved(first, last, to); });
}

void ModelBase::changed(int first, int last, uint64_t fields)
{
    if (last < first || fields == 0)
        return;
    ++revision_;
    tell([&](ModelListener* l) { l->model_changed(first, last, fields); });
}

void ModelBase::reset()
{
    ++revision_;
    tell([&](ModelListener* l) { l->model_reset(); });
}

//-----------------------------------------------------------------------------
// ModelQueue
//-----------------------------------------------------------------------------

namespace {

// Past this many notices a frame, one reset replaces them all. Notices that
// merge count once, so only a burst of scattered ones gets here.
constexpr size_t kFoldAt = 4096;

} // namespace

ModelQueue::~ModelQueue()
{
    if (model_)
        model_->unlisten(this);
}

bool ModelQueue::follow(ModelBase* m)
{
    if (m == model_)
        return false;
    if (model_)
        model_->unlisten(this);
    model_ = m;
    if (model_)
        model_->listen(this);
    model_reset();
    return true;
}

void ModelQueue::push(const ModelOp& op)
{
    // Nothing is waiting for a frame to see this unless one is asked for: a
    // model changed by app code between frames has to wake the host.
    want_next_frame();
    if (wake)
        wake->mark();

    if (!ops_.empty() && ops_.back().kind == ModelOp::Reset)
        return;   // whatever follows a reset is part of it

    if (op.kind != ModelOp::Reset && !ops_.empty() && merge(ops_.back(), op))
        return;

    // Past the point, a burst of changes only -- rows drawn again, none come,
    // gone or moved -- is one change over all of them: the rows are where they
    // were, so what is selected and the current row stay. Folded into a reset,
    // An app's 10,000 folder sizes arriving at once (one row each, scattered)
    // started its list again and sent the keys back to the first row.
    if (op.kind == ModelOp::Change && ops_.size() >= kFoldAt)
    {
        ModelOp all = op;
        bool    only_changes = true;
        for (const ModelOp& b : ops_)
        {
            if (b.kind != ModelOp::Change)
            {
                only_changes = false;
                break;
            }
            all.first   = b.first < all.first ? b.first : all.first;
            all.last    = b.last > all.last ? b.last : all.last;
            all.fields |= b.fields;
        }
        if (only_changes)
        {
            folded_ += (unsigned)ops_.size();
            ops_.clear();
            ops_.push_back(all);
            return;
        }
    }

    if (op.kind == ModelOp::Reset || ops_.size() >= kFoldAt)
    {
        if (op.kind != ModelOp::Reset)
            ++folded_;
        ops_.clear();
        ModelOp r;
        r.kind = ModelOp::Reset;
        ops_.push_back(r);
        return;
    }
    ops_.push_back(op);
}

// Whether `op`, coming right after `b`, can be written into `b`: the two say the
// same as one notice would.
bool ModelQueue::merge(ModelOp& b, const ModelOp& op)
{
    const int k = op.last - op.first + 1;
    if (b.kind != op.kind || k <= 0)
        return false;
    switch (op.kind)
    {
    case ModelOp::Change:
        // Touching or overlapping rows: what a model editing row after row in a
        // loop sends.
        if (op.first <= b.last + 1 && op.last >= b.first - 1)
        {
            b.first   = op.first < b.first ? op.first : b.first;
            b.last    = op.last > b.last ? op.last : b.last;
            b.fields |= op.fields;
            return true;
        }
        return false;

    case ModelOp::Insert:
        // Rows inserted among, or right after, the rows `b` inserted: appending
        // one at a time, or inserting one at a time at the same place.
        if (op.first >= b.first && op.first <= b.last + 1)
        {
            b.last += k;
            return true;
        }
        return false;

    case ModelOp::Remove:
        // Rows removed where `b`'s removal closed up, or just before it --
        // removing one at a time at the same index, or walking backwards. In
        // the rows before `b`, that is one run starting at op.first.
        if (op.first <= b.first && b.first <= op.last + 1)
        {
            const int total = (b.last - b.first + 1) + k;
            b.first = op.first;
            b.last  = op.first + total - 1;
            return true;
        }
        return false;

    default:
        return false;
    }
}

void ModelQueue::model_inserted(int first, int last)
{
    ModelOp op;
    op.kind  = ModelOp::Insert;
    op.first = first;
    op.last  = last;
    push(op);
}

void ModelQueue::model_removed(int first, int last)
{
    ModelOp op;
    op.kind  = ModelOp::Remove;
    op.first = first;
    op.last  = last;
    push(op);
}

void ModelQueue::model_moved(int first, int last, int to)
{
    ModelOp op;
    op.kind  = ModelOp::Move;
    op.first = first;
    op.last  = last;
    op.to    = to;
    push(op);
}

void ModelQueue::model_changed(int first, int last, uint64_t fields)
{
    ModelOp op;
    op.kind   = ModelOp::Change;
    op.first  = first;
    op.last   = last;
    op.fields = fields;
    push(op);
}

void ModelQueue::model_reset()
{
    ModelOp op;
    op.kind = ModelOp::Reset;
    push(op);
}

void ModelQueue::model_gone(ModelBase* m)
{
    if (m != model_)
        return;
    model_ = nullptr;
    model_reset();
}

} // namespace dil
