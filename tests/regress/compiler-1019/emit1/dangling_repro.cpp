// emit1: standalone reproduction of the shape dilc emits for
//     for x in rows()[0] { ... }        (forin_temp_index.dil, line 11)
//     rows()[0].indexOf(2)              (listbuiltin_temp_ref.dil, line 16)
// dil::at is copied verbatim from dil/runtime/dil.h:3458-3466. Build and run
// under AddressSanitizer:
//     cl /nologo /std:c++17 /EHsc /Zi /fsanitize=address dangling_repro.cpp
//     dangling_repro.exe
// Expected: heap-use-after-free in both loops.
#include <cstdio>
#include <vector>

namespace dil {
inline void index_out_of_range(int, int, int) {}
template <class T>
const T& at(const std::vector<T>& v, int i, int line)
{
    if (i >= 0 && (size_t)i < v.size())
        return v[(size_t)i];
    index_out_of_range(line, i, (int)v.size());
    static const T fallback{};
    return fallback;
}
} // namespace dil

static std::vector<std::vector<int>> fn_rows()
{
    return { { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 }, { 4 } };
}

int main()
{
    // What dilc writes for `for x in rows()[0] { s += x }`:
    int l0_s = 0;
    for (const auto& l1_x : dil::at(fn_rows(), 0, 11))
        l0_s += l1_x;
    std::printf("sum %d\n", l0_s);

    // What dilc writes for `rows()[0].indexOf(2)`:
    const int found = [&]() -> int {
        const auto& dil_xs0_ = dil::at(fn_rows(), 0, 16);
        for (size_t dil_i_ = 0; dil_i_ < dil_xs0_.size(); ++dil_i_)
            if (dil_xs0_[dil_i_] == 2)
                return (int)dil_i_;
        return -1;
    }();
    std::printf("found %d\n", found);
    return 0;
}
