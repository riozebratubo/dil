// The app-side classes tests/net-req/req_test.req maps its answers into.
//
// The point of them is variety, because what the generated mapping has to cope
// with is whatever the app already has: a plain struct written through its
// fields, a class with nothing but setters, one with a setter for a member and
// a field for the next, and a model that is not dil::VecModel but has the same
// calls.
//
// Named app:: rather than test:: because that is what a .req's `native { }`
// block would name in a real app, and the generated code has to reach it from
// inside namespace req.
#pragma once

#include <stdint.h>

#include <string>
#include <utility>
#include <vector>

namespace app {

// A plain struct: every member is a field, and the mapping writes it.
struct Tag
{
    std::string name;
    int64_t     weight = 0;
};

// Setters and nothing else -- what a class with a private state looks like.
class Address
{
public:
    void set_city(std::string v) { city_ = std::move(v); }
    void set_zip(std::string v) { zip_ = std::move(v); }

    const std::string& city() const { return city_; }
    const std::string& zip() const { return zip_; }

private:
    std::string city_;
    std::string zip_;
};

// One of each: `age` is written through set_age(), which is what a
// DIL-generated screen looks like -- and the counter proves the setter was
// what ran, not some field -- while everything else is a plain member.
struct Person
{
    int64_t                  age_   = 0;
    int                      sets   = 0;
    std::string              name;
    double                   score  = 0.0;
    bool                     active = false;
    std::string              nickname = "unset";
    int64_t                  rank   = 0;
    Address                  home;
    std::vector<Tag>         tags;
    std::vector<std::string> words;

    void set_age(int64_t v)
    {
        age_ = v;
        ++sets;
    }
};

struct Contact
{
    std::string id;
    std::string name;
    int64_t     age = 0;
};

// A model shaped like dil::VecModel<Row> and nothing else: fill_model() and
// merge_model() are duck-typed on purpose, because the expression in the .req
// names whatever the app already has. It keeps a log of what it was told to
// do, so the merge test can see that a row which survived was set rather than
// thrown away and made again.
struct Contacts
{
    std::vector<Contact> rows;
    std::string          log;

    int            count() const { return (int)rows.size(); }
    const Contact& row(int i) const { return rows[(size_t)i]; }

    void assign(std::vector<Contact> v)
    {
        rows = std::move(v);
        log += "assign;";
    }

    void set(int i, const Contact& r)
    {
        rows[(size_t)i] = r;
        log += "set " + std::to_string(i) + ";";
    }

    void insert(int at, const Contact& r)
    {
        rows.insert(rows.begin() + at, r);
        log += "insert " + std::to_string(at) + ";";
    }

    void remove(int at, int n)
    {
        rows.erase(rows.begin() + at, rows.begin() + at + n);
        log += "remove " + std::to_string(at) + "," + std::to_string(n) + ";";
    }

    void move(int from, int to)
    {
        Contact one = rows[(size_t)from];
        rows.erase(rows.begin() + from);
        rows.insert(rows.begin() + to, one);
        log += "move " + std::to_string(from) + "->" + std::to_string(to) + ";";
    }
};

// What `into model "app::contacts()"` names.
inline Contacts& contacts()
{
    static Contacts c;
    return c;
}

} // namespace app
