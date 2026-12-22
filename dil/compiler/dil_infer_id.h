// dilc: the id a block gets when it does not say one.
//
// Shared by the .req and .qry front ends, so
// that a request and a query named alike are looked up alike: the block's name
// with its leading capital lower-cased -- a whole leading acronym, if it starts
// with one.
//
//     GetPosts -> getPosts      URLCache -> urlCache      ID -> id      URL2 -> url2
//
// An explicit `id:` always wins, and is what a block written for a registry
// that other code already names by string keeps; inference only fills a gap.
#pragma once

#include <string>

namespace dilc {

inline std::string infer_id(const std::string& name)
{
    auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
    auto lower = [](char c) { return c >= 'a' && c <= 'z'; };

    size_t run = 0;
    while (run < name.size() && upper(name[run]))
        ++run;

    std::string out = name;
    if (run == 0)
        return out;

    // The whole name is capitals (ID, URL): all of it is the acronym.
    size_t count = run;
    if (run < name.size() && run > 1 && lower(name[run]))
        count = run - 1;   // URLCache: the C begins the next word
    for (size_t i = 0; i < count; ++i)
        out[i] = (char)(out[i] - 'A' + 'a');
    return out;
}

} // namespace dilc
