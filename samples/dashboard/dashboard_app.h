// samples/dashboard: the C++ behind the screen -- the store the documents read
// (dil::dyn::store()), filled at start and moved on by a Timer, as a live
// dashboard's numbers would be by a server.
#pragma once

#include "dil/dyn/dil_dyn.h"
#include "dil/runtime/dil_log.h"

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>

namespace app {

inline dil::json::Value person(const char* name, const char* role, int tasks)
{
    dil::json::Value p = dil::json::object();
    p["name"]  = name;
    p["role"]  = role;
    p["tasks"] = tasks;
    return p;
}

inline unsigned& seed()
{
    static unsigned s = 12345;
    return s;
}

inline int roll(int n)
{
    seed() = seed() * 1103515245u + 12345u;
    return (int)((seed() >> 16) % (unsigned)n);
}

inline std::string money(int cents)
{
    char b[32];
    snprintf(b, sizeof b, "$%d.%02d", cents / 100, cents % 100);
    return b;
}

// What every document can read from the start.
inline void start()
{
    dil::dyn::Store& s = dil::dyn::store();
    s.set("visitors", 1204);
    s.set("orders", 87);
    s.set("revenue", money(912345));
    s.set("uptime", "99.98%");
    s.set("accent", "#3366ff");
    s.set("updated", "just now");
    dil::VecModel<dil::json::Value>& people = s.list("people");
    if (people.count() == 0)
    {
        people.append(person("Ada", "Engineering", 4));
        people.append(person("Grace", "Compilers", 7));
        people.append(person("Edsger", "Algorithms", 2));
    }
}

// A second of a live dashboard: one set per key, which reaches only the nodes
// that read it.
inline void tick(int n)
{
    dil::dyn::Store& s = dil::dyn::store();
    s.set("visitors", (int)s.get("visitors").to_int() + roll(9));
    if (roll(3) == 0)
        s.set("orders", (int)s.get("orders").to_int() + 1);
    s.set("revenue", money(912345 + n * 731 + roll(500)));
    s.set("updated", std::to_string(n) + " s ago");
    // A row changing in place: the repeat re-reads only that copy.
    dil::VecModel<dil::json::Value>& people = s.list("people");
    if (people.count() > 0)
    {
        const int i = roll(people.count());
        dil::json::Value p = people.row(i);
        p["tasks"] = (int)p["tasks"].to_int() + 1;
        people.set(i, p);
    }
}

inline void add_person()
{
    static const char* const names[] = { "Barbara", "Donald", "Frances", "John", "Katherine", "Niklaus" };
    dil::VecModel<dil::json::Value>& people = dil::dyn::store().list("people");
    people.append(person(names[people.count() % 6], "New", 0));
}

inline void remove_person()
{
    dil::VecModel<dil::json::Value>& people = dil::dyn::store().list("people");
    if (people.count() > 0)
        people.remove(people.count() - 1);
}

inline void set_accent(const std::string& c) { dil::dyn::store().set("accent", c); }

// Budget, measured where it matters: a 1,000-node document (a
// Column of 333 Row > Rectangle + Text cards) parsed and built, best of 10.
// What the screen's log and logcat show at start.
inline std::string measure_build()
{
    std::string doc = "{\"type\":\"Column\",\"spacing\":4,\"children\":[";
    for (int i = 0; i < 333; ++i)
        doc += std::string(i ? "," : "") +
               "{\"type\":\"Row\",\"spacing\":8,\"children\":["
               "{\"type\":\"Rectangle\",\"width\":24,\"height\":24,\"radius\":4,\"color\":\"#3366ff\"},"
               "{\"type\":\"Text\",\"text\":\"Card " + std::to_string(i) + "\",\"font\":{\"pixelSize\":16}}]}";
    doc += "]}";
    double best = 1e9;
    int    nodes = 0;
    for (int r = 0; r < 10; ++r)
    {
        const auto t0 = std::chrono::steady_clock::now();
        dil::dyn::BuildReport rep;
        std::unique_ptr<dil::dyn::Tree> t = dil::dyn::build(doc, rep);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        nodes = t ? t->size() : 0;
        best  = ms < best ? ms : best;
    }
    char b[128];
    snprintf(b, sizeof b, "build: %d nodes in %.2f ms (%.2f us/node), best of 10", nodes, best,
             nodes ? best * 1000.0 / nodes : 0.0);
    dil::log_info("dashboard", "%s", b);
    return b;
}

} // namespace app
