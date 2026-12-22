// The BT probe's three lists, as model rows the screen repeats.
//
// Its own translation unit for the reason fetch_json.cpp is one: it names
// ui::Row, which only the generated header defines -- and btprobe_app.h, which
// the screen's `native { }` block includes, is included from inside that
// header. So the templates call these, and this does the naming.

#include "btprobe_app.h"

#include "btprobe.dil.h"

#include "dil/runtime/dil_model.h"

namespace app {
namespace {

// Created on first use: a screen built during static initialisation must not
// find one half-made.
dil::VecModel<ui::Row>& list(int which)
{
    static dil::VecModel<ui::Row> found, chars, classic;
    return which == kFound ? found : which == kChars ? chars : classic;
}

} // namespace

dil::Model<ui::Row>* rows(int which) { return &list(which); }

void rows_put(int which, int index, const std::string& title, const std::string& detail)
{
    dil::VecModel<ui::Row>& m = list(which);
    ui::Row                 r;
    r.title  = title;
    r.detail = detail;
    if (index >= m.count())
        m.append(r);
    else
    {
        const ui::Row& was = m.row(index);
        if (was.title != r.title || was.detail != r.detail)
            m.set(index, r);
    }
}

void rows_clear(int which) { list(which).clear(); }

} // namespace app
