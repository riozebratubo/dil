// `result json array ... into model` -- the rows, into the model the .req named.
//
// The mapping itself is the same as any other array result: the worker parses
// the answer and walks it into a std::vector<Row>. What is here is the last
// step, and the one that cannot happen on a worker, because it touches rows a
// view is built from and notifies listeners: putting those rows into the
// model. Generated code calls one of these on the frame thread.
//
//     result json array path "/people" into model "app::contacts()" {
//         type native "app::Contact"
//         member string "id"
//         member string "name"
//     }
//
// Two behaviours, and the .req chooses:
//
//   no `key`     every row replaced -- assign(), one reset, delegates start
//                again from nothing.
//   key "id"     merged -- a row whose key is still there keeps its place and
//                its delegate, which is what keeps an animation running, a
//                button pressed or a text field being edited alive across a
//                refresh.
//
// Templates, and duck-typed on purpose: the expression in the .req names
// whatever the app already has, and dilc cannot see it. A model that does not
// have the calls below is a C++ error in the generated file, with the .req
// file and line in the comment above it. dil::VecModel<Row> has all of them,
// and is what most apps will name.
#pragma once

#include <stddef.h>

#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace dil {
namespace net {
namespace req {

// Every row replaced. Needs assign(std::vector<Row>).
template <class Model, class Row>
void fill_model(Model& m, std::vector<Row>&& rows)
{
    m.assign(std::move(rows));
}

// Merged by key, in the answer's order. Needs count(), row(i), set(i, row),
// insert(at, row), remove(at, n) and move(from, to).
//
// Row i of the answer is the first row from position i onwards with its key,
// so a list that came back unchanged, or with something appended, moves
// nothing; a reordering moves each row that changed place once, which is the
// price of keeping the delegates that survived it. Every row that stays is
// still written through set(), since a Row need not be comparable -- what the
// merge preserves is the delegate, not the work of touching it.
//
// Finding that row: the rows from position i onwards are always the old rows
// not taken yet, in their old order (a row taken is moved to i, a new one put
// at i). So a key's old rows, and a count of the old rows still waiting
// before each one, say where it is now: O(n log n) in all, where looking
// along the model for every row of the answer was O(n * m) (review
// 2026-11-08). A key without < -- the .req's key is a string or a number,
// but the model is the app's -- is still looked for along the model.
namespace detail {

template <class T, class = void>
struct ordered : std::false_type
{
};
template <class T>
struct ordered<T, decltype((void)(std::declval<const T&>() < std::declval<const T&>()))>
    : std::true_type
{
};

// How many of the old rows [0, r) are still waiting: a Fenwick tree.
struct Waiting
{
    std::vector<int> t;
    explicit Waiting(int n) : t((size_t)n + 1, 0)
    {
        for (int i = 1; i <= n; ++i)
        {
            t[(size_t)i] += 1;
            const int up = i + (i & -i);
            if (up <= n)
                t[(size_t)up] += t[(size_t)i];
        }
    }
    void take(int r)
    {
        for (int i = r + 1; i < (int)t.size(); i += i & -i)
            --t[(size_t)i];
    }
    int before(int r) const
    {
        int s = 0;
        for (int i = r; i > 0; i -= i & -i)
            s += t[(size_t)i];
        return s;
    }
};

template <class Model, class Row, class Key>
void merge_scan(Model& m, std::vector<Row>& rows, Key& key)
{
    const int n = (int)rows.size();
    for (int i = 0; i < n; ++i)
    {
        const auto want = key(rows[(size_t)i]);
        int at = -1;
        for (int j = i; j < m.count(); ++j)
            if (key(m.row(j)) == want)
            {
                at = j;
                break;
            }
        if (at < 0)
        {
            m.insert(i, rows[(size_t)i]);
            continue;
        }
        if (at != i)
            m.move(at, i);
        m.set(i, rows[(size_t)i]);
    }
}

template <class Model, class Row, class Key>
void merge_indexed(Model& m, std::vector<Row>& rows, Key& key)
{
    using K = typename std::decay<decltype(key(rows[0]))>::type;
    const int old = m.count();
    // Each key's old rows, in their old order, and how far along each list
    // the rows taken already go.
    std::map<K, std::vector<int>> of;
    for (int r = 0; r < old; ++r)
        of[K(key(m.row(r)))].push_back(r);
    std::map<K, size_t> used;
    Waiting waiting(old);

    const int n = (int)rows.size();
    for (int i = 0; i < n; ++i)
    {
        const K want = K(key(rows[(size_t)i]));
        int r = -1;
        const auto it = of.find(want);
        if (it != of.end())
        {
            size_t& u = used[want];
            if (u < it->second.size())
                r = it->second[u++];
        }
        if (r < 0)
        {
            m.insert(i, rows[(size_t)i]);
            continue;
        }
        const int at = i + waiting.before(r);
        waiting.take(r);
        if (at != i)
            m.move(at, i);
        m.set(i, rows[(size_t)i]);
    }
}

} // namespace detail

template <class Model, class Row, class Key>
void merge_model(Model& m, std::vector<Row>&& rows, Key key)
{
    const int n = (int)rows.size();
    if (n > 0)
    {
        using K = typename std::decay<decltype(key(rows[0]))>::type;
        if constexpr (detail::ordered<K>::value)
            detail::merge_indexed(m, rows, key);
        else
            detail::merge_scan(m, rows, key);
    }

    // Whatever the answer no longer has, from the end.
    if (m.count() > n)
        m.remove(n, m.count() - n);
}

} // namespace req
} // namespace net
} // namespace dil
