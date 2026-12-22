// The app-side class req_element.req maps an answer into.
//
// A plain struct with one member behind a setter, so that the generated
// mapping picks a setter for one member and a field for the next -- the same
// rule `result.<member>` reads it back with.
#pragma once

#include <string>

namespace app {

struct Person
{
    int64_t     age    = 0;
    std::string name;
    double      score  = 0.0;
    bool        active = false;

    // Behind a setter, so DIL_REQ_SET and DIL_REQ_GET both take that path for
    // this one and the field path for the rest.
    void               set_city(std::string v) { city_ = std::move(v); }
    const std::string& city() const { return city_; }

private:
    std::string city_;
};

} // namespace app
