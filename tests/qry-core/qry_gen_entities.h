// The app's own classes, for qry_gen.qry: what `instance:` and `entity:` name.
//
// Written the ways real code is: a plain struct with public fields (`Post`), a
// struct with a single member (`TextOnly`, to show a column with no member is
// left to the database), a class with getters and setters (`PostCls`), members
// named unlike their columns (`PostMapped`) and a codec with both halves.
#pragma once

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

namespace app {

enum class Rank { Low = 0, Mid = 5, High = 9 };

// A struct with public fields named as the columns. `created` and `tags` are
// columns it has no member for.
struct Post
{
    int64_t                id = 0;
    std::string            text;
    std::optional<int64_t> user_id;
    std::string            kind;
    std::optional<double>  score;
    std::vector<uint8_t>   data;
    Rank                   level = Rank::Low;
};

// One member: an insert writes `text`, and the database fills the rest.
struct TextOnly
{
    std::string text;
};

// Getters and setters, camelCase members (`map natural camel`).
class PostCls
{
public:
    void set_id(int64_t v) { id_ = v; }
    void set_text(const std::string& v) { text_ = v; }
    void set_userId(std::optional<int64_t> v) { userId_ = v; }

    int64_t                id() const { return id_; }
    const std::string&     text() const { return text_; }
    std::optional<int64_t> userId() const { return userId_; }

private:
    int64_t                id_ = 0;
    std::string            text_;
    std::optional<int64_t> userId_;
};

// Members named unlike the columns, for explicit `map` lines.
struct PostMapped
{
    int64_t                  key = 0;
    std::string              body;
    int64_t                  owner = 0;   // 0 is NULL in the column
    std::vector<std::string> tags;
};

// `via "app::TagsCodec"`: a comma-separated TEXT column and a list.
struct TagsCodec
{
    static std::string to_db(const std::vector<std::string>& tags)
    {
        std::string out;
        for (size_t i = 0; i < tags.size(); ++i)
            out += (i ? "," : "") + tags[i];
        return out;
    }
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

} // namespace app
