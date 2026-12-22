"""v9 stage 6, answer 27: a burst of notices merges. An insert touching the rows
the previous insert added, or a removal touching where the previous removal
closed up, becomes one range, as touching changes already did; only a burst
that will not merge and runs past 4,096 notices in a frame folds into a reset,
which starts every copy again."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

c = Patch('dil/runtime/dil_model.cpp')
c.rep(r'''// Past this many notices a frame, one reset replaces them all.
constexpr size_t kFoldAt = 256;''', r'''// Past this many notices a frame, one reset replaces them all. Notices that
// merge count once, so only a burst of scattered ones gets here.
constexpr size_t kFoldAt = 4096;''')
c.rep(r'''    if (!ops_.empty() && ops_.back().kind == ModelOp::Reset)
        return;   // whatever follows a reset is part of it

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

    // Two changes to touching or overlapping rows are one change, which is
    // what a model editing row after row in a loop sends.
    if (op.kind == ModelOp::Change && !ops_.empty() && ops_.back().kind == ModelOp::Change)
    {
        ModelOp& b = ops_.back();
        if (op.first <= b.last + 1 && op.last >= b.first - 1)
        {
            b.first   = op.first < b.first ? op.first : b.first;
            b.last    = op.last > b.last ? op.last : b.last;
            b.fields |= op.fields;
            return;
        }
    }
    ops_.push_back(op);''', r'''    if (!ops_.empty() && ops_.back().kind == ModelOp::Reset)
        return;   // whatever follows a reset is part of it

    if (op.kind != ModelOp::Reset && !ops_.empty() && merge(ops_.back(), op))
        return;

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
    }''')
c.save()

h = Patch('dil/runtime/dil_model.h')
h.rep(r'''private:
    void push(const ModelOp& op);''', r'''private:
    void push(const ModelOp& op);
    static bool merge(ModelOp& into, const ModelOp& op);''')
h.save()
print('ok')
