// queue-runtime-test.cpp ported onto dil/test. Same
// dil::ModelQueue merge-and-replay checks, just DIL_TESTs instead of a
// hand-rolled check()/main().
//
//   .\tests\runtime-models-views\queue-runtime-dtest.ps1
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_model.h"
#include "dil/test/dil_test.h"

#include <string>
#include <vector>

namespace {

void check(bool ok, const std::string& what)
{
    EXPECT2(ok, what);
}

void same(long got, long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

// Rows are ids; a row made this frame has an id at or past `fresh`.
struct Rows
{
    dil::VecModel<int> model;
    dil::ModelQueue    queue;
    std::vector<int>   before;
    int                next = 0;

    explicit Rows(int n)
    {
        std::vector<int> v;
        for (int i = 0; i < n; ++i)
            v.push_back(next++);
        model.assign(v);
        queue.follow(&model);
        queue.clear();
        before = v;
    }

    void insert(int at) { model.insert(at, next++); }
    void remove(int at) { model.remove(at); }
    int  count() const { return model.count(); }

    // What is queued, replayed onto `before`, against what the model has now.
    bool replays(const std::string& what)
    {
        const int fresh = before.empty() ? 0 : *std::max_element(before.begin(), before.end()) + 1;
        const std::vector<dil::ModelOp> ops = queue.ops();
        std::vector<int*> v;
        std::vector<int>  store(before);
        for (int& x : store)
            v.push_back(&x);
        static int made = -1;
        bool fits = true;
        for (const dil::ModelOp& op : ops)
        {
            if (op.kind == dil::ModelOp::Reset)
                fits = false;
            else if (!dil::apply_op(v, op, [](int) { return &made; }, [](int*) {}))
                fits = false;
        }
        bool ok = true;
        if (fits)
        {
            ok = (int)v.size() == model.count();
            for (int i = 0; ok && i < model.count(); ++i)
            {
                const int want = model.row(i);
                ok = v[(size_t)i] == &made ? want >= fresh : (*v[(size_t)i] == want && want < fresh);
            }
        }
        check(ok, what + ": the notices replay to the model's rows");
        queue.clear();
        before.clear();
        for (int i = 0; i < model.count(); ++i)
            before.push_back(model.row(i));
        return fits;
    }
};

} // namespace

DIL_TEST(QueueRuntime, merging)
{
    {
        Rows r(100);
        for (int i = 0; i < 1000; ++i)
            r.insert(50);
        same((long)r.queue.ops().size(), 1, "1,000 inserts at one place are one insert");
        same((long)r.queue.ops()[0].last - r.queue.ops()[0].first + 1, 1000, "of 1,000 rows");
        r.replays("inserting at one place");
    }
    {
        Rows r(10);
        for (int i = 0; i < 500; ++i)
            r.insert(r.count());
        same((long)r.queue.ops().size(), 1, "500 appends are one insert");
        r.replays("appending");
    }
    {
        Rows r(10);
        for (int at : { 3, 4, 3, 6, 5 })
            r.insert(at);   // each among the rows inserted before it, or right after them
        same((long)r.queue.ops().size(), 1, "inserts among the inserted rows merge");
        r.replays("inserting among new rows");
    }
    {
        Rows r(1000);
        for (int i = 0; i < 300; ++i)
            r.remove(400);
        same((long)r.queue.ops().size(), 1, "300 removals at one index are one removal");
        same((long)r.queue.ops()[0].first, 400, "from row 400");
        same((long)r.queue.ops()[0].last, 699, "to row 699");
        r.replays("removing at one index");
    }
    {
        Rows r(1000);
        for (int i = 0; i < 300; ++i)
            r.remove(700 - i);   // walking backwards
        same((long)r.queue.ops().size(), 1, "removals walking backwards are one removal");
        same((long)r.queue.ops()[0].first, 401, "from row 401");
        r.replays("removing backwards");
    }
    {
        Rows r(1000);
        r.remove(10);
        r.remove(20);   // not touching
        r.insert(5);
        r.insert(900);
        same((long)r.queue.ops().size(), 4, "scattered notices stay apart");
        r.replays("scattered");
    }
    {
        Rows r(100);
        for (int i = 0; i < 2000; ++i)
        {
            r.insert(10);
            r.remove(60);   // an insert and a removal, alternating: nothing merges
        }
        same((long)r.queue.ops().size(), 4000, "4,000 unmergeable notices are still kept");
        same((long)r.queue.folded(), 0, "none folded");
        r.replays("4,000 alternating");
        for (int i = 0; i < 2100; ++i)
        {
            r.insert(10);
            r.remove(60);
        }
        check(r.queue.ops().size() == 1 && r.queue.ops()[0].kind == dil::ModelOp::Reset,
              "past 4,096 a burst that will not merge is a reset");
        check(!r.replays("folded"), "which starts again");
    }
    {
        // 10,000 rows changed one at a time in no order (an app's folder sizes
        // arriving): past 4,096 they are one change over all of them, not a
        // reset -- rows that only changed keep the view's selection.
        Rows r(20000);
        uint32_t seed = 7;
        int      lo = 1 << 30, hi = -1;
        for (int i = 0; i < 10000; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            const int at = 1 + (int)((seed >> 8) % 19990u);
            lo = at < lo ? at : lo;
            hi = at > hi ? at : hi;
            r.model.changed(at, at);
        }
        check(r.queue.ops().size() == 1 && r.queue.ops()[0].kind == dil::ModelOp::Change,
              "10,000 scattered changes are one change, not a reset");
        same((long)r.queue.ops()[0].first, lo, "from the first row changed");
        same((long)r.queue.ops()[0].last, hi, "to the last");
        check(r.queue.folded() > 0, "said as folded");
        check(r.replays("changes folded"), "which replays");
    }
    {
        // Changes with a structural notice among them still start again.
        Rows r(20000);
        r.insert(5);
        for (int i = 0; i < 5000; ++i)
            r.model.changed((i * 7919) % 19000 + 10, (i * 7919) % 19000 + 10);
        check(r.queue.ops().size() == 1 && r.queue.ops()[0].kind == dil::ModelOp::Reset,
              "an insert among 5,000 scattered changes is a reset");
        r.queue.clear();
    }
}

// Random edits, a random number a frame, some bunched at one place, and each
// frame's notices replayed.
DIL_TEST(QueueRuntime, fuzz)
{
    Rows     r(200);
    uint32_t seed    = 12345;
    auto     rnd     = [&](int n) {
        seed = seed * 1664525u + 1013904223u;
        return n > 0 ? (int)((seed >> 8) % (uint32_t)n) : 0;
    };
    int frames = 0;
    for (int f = 0; f < 3000; ++f)
    {
        const int edits = 1 + rnd(40);
        int       spot  = rnd(r.count() + 1);
        for (int e = 0; e < edits; ++e)
        {
            if (rnd(4) == 0)
                spot = rnd(r.count() + 1);   // somewhere else
            const int kind = rnd(3);
            if (kind == 0 || r.count() < 20)
                r.insert(spot > r.count() ? r.count() : spot + rnd(2) * (spot < r.count() ? 1 : 0));
            else if (kind == 1)
            {
                const int at = spot >= r.count() ? r.count() - 1 : spot;
                r.remove(at);
                if (rnd(2) && spot > 0)
                    --spot;
            }
            else
            {
                const int at = rnd(r.count());
                r.model.set(at, r.model.row(at));   // a change
            }
        }
        if (!r.replays("fuzz frame " + std::to_string(f)))
            break;
        ++frames;
    }
    same(frames, 3000, "3,000 frames of random edits replayed");
}
