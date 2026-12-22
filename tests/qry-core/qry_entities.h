// The app's own classes, for qry_map.qry: what `entity: native "..."` names.
//
// Written the ways real code is: plain structs with public fields, a class with
// setters and private state, an optional for a column that may be NULL, an enum
// stored as an integer and one stored by name (with a from_name() beside it,
// which is how a text-stored enum of the app's own is read), and a codec for
// `via`.
#pragma once

#include <stdint.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace app {

enum class Rank { Low = 0, Mid = 5, High = 9 };

enum class Kind { Book, Film };

// Found by argument-dependent lookup when a TEXT column is read into a Kind.
inline bool from_name(const std::string& s, Kind& out)
{
    if (s == "Book")
    {
        out = Kind::Book;
        return true;
    }
    if (s == "Film")
    {
        out = Kind::Film;
        return true;
    }
    return false;
}

// Public fields; `map natural` takes the columns of the same name.
struct Item
{
    int64_t                id = 0;
    std::string            title;
    std::optional<int64_t> user_id;
    Rank                   level = Rank::Low;
    Kind                   kind = Kind::Book;
    std::optional<double>  price;
    bool                   done = false;
    std::string            note;
};

// The same row with camelCase members, for `map natural camel`.
struct ItemCamel
{
    int64_t                id = 0;
    std::string            title;
    std::optional<int64_t> userId;
    bool                   done = false;
};

// Members named unlike the columns, for explicit `map` lines.
struct ItemMapped
{
    int64_t                  id = 0;
    std::string              heading;
    int64_t                  owner = 0;
    std::string              note;
    std::vector<std::string> tags;
};

// `via "app::TagsCodec"`: a comma-separated TEXT column into a list.
struct TagsCodec
{
    static std::vector<std::string> from_db(const std::string& s)
    {
        std::vector<std::string> out;
        size_t                   at = 0;
        while (at < s.size())
        {
            const size_t comma = s.find(',', at);
            out.push_back(s.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
            if (comma == std::string::npos)
                break;
            at = comma + 1;
        }
        return out;
    }
};

// A class with setters and state of its own: no public fields.
class Owner
{
public:
    void set_id(int64_t v) { id_ = v; }
    void set_name(const std::string& v) { name_ = v; }

    int64_t            id() const { return id_; }
    const std::string& name() const { return name_; }

private:
    int64_t     id_ = 0;
    std::string name_;
};

// What the described `legacy_log` table has, and no more.
struct LogRow
{
    int64_t     id = 0;
    std::string line;
};

struct Blob
{
    int64_t              id = 0;
    std::vector<uint8_t> data;
};

// A codec that runs a query while a row is being read, from the one place the
// test can reach: the hook is set by the test.
struct Nested
{
    std::string title;
};

inline std::function<void()>& nested_hook()
{
    static std::function<void()> h;
    return h;
}

struct NestedCodec
{
    static std::string from_db(const std::string& s)
    {
        if (nested_hook())
            nested_hook()();
        return s + "!";
    }
};

} // namespace app
