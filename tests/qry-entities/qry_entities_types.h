// The app's own classes for qry_entities.qry: written the
// ways ported code is, with snake_case columns on one side and camelCase
// accessors on the other, so that `map natural` has to find setUserId() and
// getUserId() by itself.
#pragma once

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

namespace ents {

// Setters only, private fields: a reader can fill it, nothing can write from it.
class SetterOnly
{
    int64_t     id_ = 0;
    std::string title_;
    int         userId_ = 0;
    bool        isDone_ = false;

public:
    void setId(int64_t v) { id_ = v; }
    void setTitle(const std::string& v) { title_ = v; }
    void setUserId(int v) { userId_ = v; }
    void setIsDone(bool v) { isDone_ = v; }

    // Not getters the mapper knows: the test reads through these.
    int64_t     peekId() const { return id_; }
    std::string peekTitle() const { return title_; }
    int         peekUserId() const { return userId_; }
    bool        peekIsDone() const { return isDone_; }
};

// Getters only (Java style and lowerCamel): something to write from.
class GetterOnly
{
public:
    int64_t     id = 0;   // the public field, read for `id`
    std::string t;
    int         u = 0;
    bool        d = false;

    std::string getTitle() const { return t; }
    int         userId() const { return u; }      // lowerCamel of user_id
    bool        isDone() const { return d; }      // lowerCamel of is_done
};

// the reference style, private fields: title()/setTitle(), userId()/setUserId(),
// isDone()/setIsDone(). Reads, writes, the new key, {row.m} and require.
class CamelStyle
{
    int64_t                id_ = 0;
    std::string            title_;
    std::optional<int64_t> userId_;
    bool                   isDone_ = false;
    std::string            note_;

public:
    int64_t id() const { return id_; }
    void    setId(int64_t v) { id_ = v; }

    std::string title() const { return title_; }
    void        setTitle(const std::string& v) { title_ = v; }

    std::optional<int64_t> userId() const { return userId_; }
    void                   setUserId(std::optional<int64_t> v) { userId_ = v; }

    bool isDone() const { return isDone_; }
    void setIsDone(bool v) { isDone_ = v; }

    // A Java-style pair for a member with no underscore.
    std::string getNote() const { return note_; }
    void        setNote(const std::string& v) { note_ = v; }
};

// A setter beside its own public field: the setter wins (and says so).
struct SetterAndField
{
    int64_t     id = 0;
    std::string title;
    int         title_calls = 0;

    void setTitle(const std::string& v)
    {
        title = "[" + v + "]";
        ++title_calls;
    }
};

// E2: setters that write down the order they are called in.
struct Recorder
{
    std::vector<std::string> calls;

    void setId(int64_t) { calls.push_back("id"); }
    void setTitle(const std::string&) { calls.push_back("title"); }
    void setUserId(int64_t) { calls.push_back("user_id"); }
    void setIsDone(bool) { calls.push_back("is_done"); }
    void setNote(const std::string&) { calls.push_back("note"); }
};

// E2: an app's Profile in small -- setProfile() resets the time and the
// energy, so they have to be set after it.
class ProfileLike
{
    int64_t       id_ = 0;
    std::string   profile_;
    unsigned long timeStop_ = 0;
    double        energy_ = 0;

public:
    int64_t       getId() const { return id_; }
    void          setId(int64_t v) { id_ = v; }
    std::string   getProfile() const { return profile_; }
    void          setProfile(const std::string& v)
    {
        if (v == profile_)
            return;
        profile_  = v;
        timeStop_ = 0;
        energy_   = 0;
    }
    unsigned long getTimeStop() const { return timeStop_; }
    void          setTimeStop(unsigned long v) { timeStop_ = v; }
    double        getEnergy() const { return energy_; }
    void          setEnergy(double v) { energy_ = v; }
};

} // namespace ents
