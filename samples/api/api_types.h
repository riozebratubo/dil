// The rows api.req maps its arrays into, and the models it fills.
//
// The whole of the sample's own C++. The generated api.req.h includes this
// (a .req's `native { }` block is pasted into its header), and api.dil names
// both structs as `native struct`s, so the screen reads the very objects the
// mapping wrote -- there is no copy and no second definition.
#pragma once

#include <string>

#include "dil/runtime/dil_model.h"

namespace app {

// One of JSONPlaceholder's ten users, as much of it as the list shows.
struct User
{
    int         id = 0;
    std::string name;
    std::string username;
    std::string email;
    std::string phone;
    std::string website;
    std::string city;      // /address/city
    std::string company;   // /company/name
};

// One post. JSONPlaceholder gives every user ten.
struct Post
{
    int         id     = 0;
    int         userId = 0;
    std::string title;
    std::string body;
};

// What `into model "app::users()"` fills, and what api.dil's ListView shows
// through `bind "app::user_rows()"`. One of each for the whole app: a
// function-local static, made the first time either side asks.
inline dil::VecModel<User>& users()
{
    static dil::VecModel<User> m;
    return m;
}

inline dil::VecModel<Post>& posts()
{
    static dil::VecModel<Post> m;
    return m;
}

// A model<T> property is bound to a pointer.
inline dil::Model<User>* user_rows() { return &users(); }
inline dil::Model<Post>* post_rows() { return &posts(); }

} // namespace app
