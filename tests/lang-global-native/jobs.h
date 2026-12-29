// The app's side of native_probe.dil: plain C++ functions, a class with a
// static, and an object reached through a function. Nothing here knows DIL
// beyond the struct the .dil declares.
#pragma once

#include <string>
#include <vector>

namespace ui { struct Ref; }

namespace app {
namespace jobs {

inline std::vector<std::string> g_log;
inline int                      g_revision_seen = 0;

void        cancel(int id);
void        unpin(const ui::Ref& pin);
bool        isPinned(const std::string& key);
std::string label(int at);
int         resume_cut(int id);

} // namespace jobs

// {snake}: nextName calls next_name, copyAll copy_all.
namespace names {
std::string next_name();
int         copy_all(int a, int b);
}

// {name} after an object: a member of what store() answers.
struct Store
{
    int total = 0;
    void add(int n) { total += n; }
    int  sum() const { return total; }
};
Store& store();

// A class with statics is named as a namespace is.
struct Tools
{
    static int twice(int x) { return 2 * x; }
};

} // namespace app
