// Entities for the qry2 probes (plain structs: the generated code reads and
// writes the public fields).
#pragma once

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

namespace probe {

struct Post
{
    int64_t     id = 0;
    std::string slug;
    std::string text;
};

struct Note
{
    int64_t                    id = 0;
    std::string                title;
    std::optional<std::string> body;
    int64_t                    stars = 0;
};

} // namespace probe
