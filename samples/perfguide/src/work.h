// The slow job of docs/PERFORMANCE.md section 9: scoring every contact against
// a query, slowly enough that doing it on the frame thread drops frames.
//
// Both entry points report into the Work global (perfguide.dil): its score,
// how long the job took, and whether one is running.

#pragma once

#include <string>

namespace work
{
// On the calling thread -- the frame thread, when a handler calls it.
void rank_blocking(const std::string& query, int rows);

// On a thread of its own; the result comes back with dil::post().
void rank_async(const std::string& query, int rows);
}
