// Classes the accessor ladders must refuse.
#pragma once

#include <stdint.h>

#include <string>

namespace negc {

// set_user_id() and setUserId(): which one is meant?
struct TwoSetters
{
    int64_t id = 0;
    int     u  = 0;
    void    set_user_id(int v) { u = v; }
    void    setUserId(int v) { u = v; }
};

// user_id() and getUserId().
struct TwoGetters
{
    int64_t id = 0;
    int     u  = 0;
    int     user_id() const { return u; }
    int     getUserId() const { return u; }
};

// Neither a setter nor a field, for an explicit line.
struct NoMember
{
    int64_t id = 0;
};

} // namespace negc
