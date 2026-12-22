// The JSON page's model: a real API's array, turned into rows a view repeats.
//
// Its own translation unit for the reason contacts.cpp is one in the demo: it
// names ui::Slide, the struct fetch.dil declares, which only the generated
// header defines -- and fetch_app.h, which the screen's `native { }` block
// includes, is included from inside that header. So the templates up there
// call this, and this includes the generated header and does the naming.
//
// It is also the honest measure the plan asks for. Mapping a JSON array onto
// typed rows by hand is these twenty lines, and they are exactly what the
// declarative layer over dil::net will one day write for itself.

#include "fetch_app.h"

#include "fetch.dil.h"

#include "dil/json/dil_json.h"
#include "dil/runtime/dil_model.h"

namespace app {
namespace {

// Created on first use: a screen built during static initialisation must not
// find it half-made.
dil::VecModel<ui::Slide>& deck()
{
    static dil::VecModel<ui::Slide> m;
    return m;
}

} // namespace

dil::Model<ui::Slide>* slides() { return &deck(); }

int fill_slides(const dil::json::Value& slideshow)
{
    std::vector<ui::Slide> rows;
    rows.reserve(slideshow["slides"].size());

    for (const dil::json::Value& s : slideshow["slides"])
    {
        ui::Slide row;
        row.title = s["title"].to_string();
        row.kind  = s["type"].to_string("-");

        // "items" is in some of httpbin's slides and not in others, which is
        // the ordinary shape of an API: a member that is not there reads as
        // nothing rather than as a mistake to check for.
        for (const dil::json::Value& item : s["items"])
        {
            if (!row.detail.empty())
                row.detail += "  -  ";
            row.detail += item.to_string();
        }

        rows.push_back(std::move(row));
    }

    const int n = (int)rows.size();

    // One notice for the lot: the view makes its rows again, and it is told
    // so rather than working it out.
    deck().assign(std::move(rows));
    return n;
}

void clear_slides() { deck().clear(); }

} // namespace app
