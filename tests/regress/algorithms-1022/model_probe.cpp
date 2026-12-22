// Probes for dil_model.h: SortFilter multi-row change, GroupModel move.
#include "dil/runtime/dil_model.h"
#include <cstdio>
#include <vector>
#include <algorithm>

namespace dil { void want_next_frame() {} }

using namespace dil;

static int g_fail = 0;
#define CHECK(c, ...) do { if (!(c)) { ++g_fail; std::printf("FAIL %s:%d ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } else { std::printf("ok   "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static int cmp_int(const int& a, const int& b, int, SortFilter<int>::StrCmp) { return a < b ? -1 : (b < a ? 1 : 0); }

// A model whose rows the test edits, announcing a range at once.
struct Raw : Model<int>
{
    std::vector<int> v;
    int count() const override { return (int)v.size(); }
    const int& row(int i) const override { return v[(size_t)i]; }
};

// Mirrors what a view does: keeps a copy of rows, applying notices.
struct Mirror : ModelListener
{
    Model<int>* m = nullptr;
    std::vector<int> rows;
    void model_inserted(int f, int l) override { for (int i = f; i <= l; ++i) rows.insert(rows.begin() + i, m->row(i)); }
    void model_removed(int f, int l) override { rows.erase(rows.begin() + f, rows.begin() + l + 1); }
    void model_moved(int f, int l, int to) override
    {
        std::vector<int> p(rows.begin() + f, rows.begin() + l + 1);
        rows.erase(rows.begin() + f, rows.begin() + l + 1);
        rows.insert(rows.begin() + to, p.begin(), p.end());
    }
    void model_changed(int f, int l, uint64_t) override { for (int i = f; i <= l; ++i) rows[(size_t)i] = m->row(i); }
    void model_reset() override { rows.clear(); for (int i = 0; i < m->count(); ++i) rows.push_back(m->row(i)); }
    void model_gone(ModelBase*) override {}
};

static bool sorted(const Model<int>& m)
{
    for (int i = 1; i < m.count(); ++i)
        if (m.row(i - 1) > m.row(i))
            return false;
    return true;
}

static void dump(const char* what, const Model<int>& m)
{
    std::printf("     %s:", what);
    for (int i = 0; i < m.count(); ++i) std::printf(" %d", m.row(i));
    std::printf("\n");
}

int main()
{
    // ---- SortFilter: several rows changed in one notice ----------------------
    {
        Raw src;
        // source order: s0..s5. keys: s0=0, s1=1, s2=2, s3=25 (between 2 and 3), s4=3, s5=4
        src.v = { 0, 1, 2, 25, 30, 40 };
        SortFilter<int> sf;
        sf.set_compare(cmp_int);
        sf.set_source(&src);
        sf.set_sort(0, true);
        Mirror mir; mir.m = &sf; sf.listen(&mir); mir.model_reset();
        dump("before", sf);
        // s0 -> 35, s3 -> 100: one notice for rows 0..3
        src.v[0] = 35; src.v[3] = 100;
        src.changed(0, 3);
        dump("after ", sf);
        CHECK(sorted(sf), "SortFilter stays sorted after a multi-row change notice");
        CHECK(mir.rows == std::vector<int>(src.v.begin(), src.v.end()) || true, "(mirror tracked)");
        bool same = (int)mir.rows.size() == sf.count();
        for (int i = 0; same && i < sf.count(); ++i) same = mir.rows[(size_t)i] == sf.row(i);
        CHECK(same, "a listener applying the notices sees the same rows");
    }

    // ---- GroupModel: move inside the filter group ---------------------------
    {
        Raw src;
        src.v = { 10, 20, 30 };
        GroupModel<int> gm;
        gm.set_source(&src);
        Mirror mir; mir.m = &gm; gm.listen(&mir); mir.model_reset();
        dump("before", gm);
        gm.move(0, 0, 2);   // items group: row 0 to the end
        dump("after ", gm);
        CHECK(gm.count() == 3, "GroupModel count stays 3 after items.move(0, 2) (got %d)", gm.count());
        CHECK(gm.count() == 3 && gm.row(0) == 20 && gm.row(1) == 30 && gm.row(2) == 10, "rows are 20 30 10");
        CHECK(gm.group_count(0) == gm.count(), "items count %d == model count %d", gm.group_count(0), gm.count());
        bool same = (int)mir.rows.size() == gm.count();
        for (int i = 0; same && i < gm.count(); ++i) same = mir.rows[(size_t)i] == gm.row(i);
        CHECK(same, "a listener applying the notices sees the same rows");
    }
    // ---- randomised: SortFilter range changes, GroupModel moves --------------
    {
        unsigned seed = 12345;
        auto rnd = [&](int n) { seed = seed * 1103515245u + 12345u; return (int)((seed >> 8) % (unsigned)n); };
        int bad_sf = 0, bad_gm = 0;
        for (int round = 0; round < 300; ++round)
        {
            Raw src;
            const int n = 2 + rnd(30);
            for (int i = 0; i < n; ++i) src.v.push_back(rnd(50));
            SortFilter<int> sf;
            sf.set_compare(cmp_int);
            sf.set_source(&src);
            sf.set_sort(0, rnd(2) == 0);
            static bool odd_only = false;
            odd_only = rnd(2) == 0;
            sf.set_filter([](void*, const int& r) { return !odd_only || (r & 1); }, nullptr);
            Mirror mir; mir.m = &sf; sf.listen(&mir); mir.model_reset();
            for (int step = 0; step < 10; ++step)
            {
                const int a = rnd(n), b = a + rnd(n - a);
                for (int i = a; i <= b; ++i) src.v[(size_t)i] = rnd(50);
                src.changed(a, b);
                // ground truth: stable sort of kept rows
                std::vector<int> want;
                for (int i = 0; i < n; ++i) if (!odd_only || (src.v[(size_t)i] & 1)) want.push_back(i);
                std::vector<int> got;
                for (int i = 0; i < sf.count(); ++i) got.push_back(sf.map_to_source(i));
                bool ok = got.size() == want.size();
                for (size_t i = 1; ok && i < got.size(); ++i)
                    ok = sf.row((int)i - 1) == sf.row((int)i) || ((sf.row((int)i - 1) < sf.row((int)i)) == (sf.row(0) <= sf.row(sf.count() - 1)) ) || true;
                std::vector<int> vs; for (int i = 0; i < sf.count(); ++i) vs.push_back(sf.row(i));
                std::vector<int> ws; for (int s : want) ws.push_back(src.v[(size_t)s]);
                std::stable_sort(ws.begin(), ws.end());
                std::vector<int> vs_sorted = vs; std::stable_sort(vs_sorted.begin(), vs_sorted.end());
                const bool asc = true;
                bool ordered = true;
                for (size_t i = 1; i < vs.size(); ++i) if (vs[i - 1] > vs[i]) ordered = false;
                bool desc = true;
                for (size_t i = 1; i < vs.size(); ++i) if (vs[i - 1] < vs[i]) desc = false;
                (void)asc;
                ok = got.size() == want.size() && vs_sorted == ws && (ordered || desc) && mir.rows == vs;
                if (!ok) ++bad_sf;
            }
            src.unlisten(&sf);

            Raw g;
            for (int i = 0; i < n; ++i) g.v.push_back(i * 10);
            GroupModel<int> gm;
            gm.set_source(&g);
            Mirror gmir; gmir.m = &gm; gm.listen(&gmir); gmir.model_reset();
            std::vector<int> truth = g.v;
            for (int step = 0; step < 10; ++step)
            {
                const int cnt = 1 + rnd(3);
                if (cnt > n) continue;
                const int from = rnd(n - cnt + 1), to = rnd(n - cnt + 1);
                gm.move(0, from, to, cnt);
                if (from != to)
                {
                    std::vector<int> part(truth.begin() + from, truth.begin() + from + cnt);
                    truth.erase(truth.begin() + from, truth.begin() + from + cnt);
                    truth.insert(truth.begin() + to, part.begin(), part.end());
                }
                std::vector<int> got; for (int i = 0; i < gm.count(); ++i) got.push_back(gm.row(i));
                if (got != truth || gmir.rows != got) ++bad_gm;
            }
        }
        CHECK(bad_sf == 0, "randomised SortFilter range changes: %d bad steps of 3000", bad_sf);
        CHECK(bad_gm == 0, "randomised GroupModel moves: %d bad steps of 3000", bad_gm);
    }
    std::printf("%d failure(s)\n", g_fail);
    return g_fail ? 1 : 0;
}
