import io

# --- api.req ----------------------------------------------------------------
p = 'tests/net-req/reqapp/api.req'
s = io.open(p, encoding='utf-8').read()

old = '''Common {
    id: common'''
new = '''native {
// The classes the mapped results below are written into.
#include "reqapp_types.h"
}

Common {
    id: common'''
assert old in s
s = s.replace(old, new, 1)

s = s.rstrip('\n') + '''

// The same answer, mapped: GET https://httpbin.org/get into app::Info.
GetInfo {
    id: info

    use request Common
    url "get"

    result json object {
        type native "app::Info"
        member string "url"                                  // path "/url"
        member string "agent" path "/headers/User-Agent": "unknown"
        member string "host"  path "/headers/Host": null     // left alone when absent
    }
}

// An array, straight into a dil::VecModel: httpbin's /json has one at
// /slideshow/slides. `key` merges, so the rows that were already there keep
// their place -- and it is what compiles merge_model() against the model DIL
// actually ships.
ListSlides {
    id: slides

    use request Common
    url "json"

    result json array path "/slideshow/slides" into model "app::slides()" key "title" {
        type native "app::Slide"
        member string "title"
        member string "type": "all"
    }
}
'''
io.open(p, 'w', encoding='utf-8', newline='').write(s)

# --- reqapp_screen.h --------------------------------------------------------
p = 'tests/net-req/reqapp/reqapp_screen.h'
s = io.open(p, encoding='utf-8').read()

old = '''} // namespace app'''
new = '''// The second half of the same story: an answer that is mapped rather than
// handed over as text. What the app writes is still only the call -- the walk
// from the document into app::Info and into the model is compiled.
template <class Screen>
void fetch_json(Screen& s)
{
    Screen* screen = &s;
    screen->set_busy(true);
    screen->set_status("Asking...");

    req::GetInfo info;
    info.send([screen](const req::GetInfo::Result& res) {
        if (!res.success)
        {
            screen->set_busy(false);
            screen->set_status(res.summary());
            return;
        }

        screen->set_status("as " + res.value.agent + " from " + res.value.host);

        // ...and then the array, into the model the .req named.
        req::ListSlides rows;
        rows.send([screen](const req::ListSlides::Result& r2) {
            screen->set_busy(false);
            if (!r2.success)
                screen->set_status(r2.summary());
            else
                screen->set_status(std::to_string(r2.row_count) + " slides, first \\"" +
                                   (app::slides().count() ? app::slides().row(0).title
                                                          : std::string("-")) +
                                   "\\"");
        });
    });
}

} // namespace app'''
assert old in s
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)

# --- reqapp.dil -------------------------------------------------------------
p = 'tests/net-req/reqapp/reqapp.dil'
s = io.open(p, encoding='utf-8').read()

old = '''    function fetch() native { app::fetch(self); }'''
new = '''    function fetch() native { app::fetch(self); }
    function fetchJson() native { app::fetch_json(self); }'''
assert old in s
s = s.replace(old, new, 1)

old = '''            Button {
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: line.bottom
                anchors.topMargin: 24
                enabled: !app.busy
                highlighted: true
                text: app.busy ? dTr("Asking...") : dTr("GET /get")
                onClicked: { app.fetch() }
            }'''
new = '''            Button {
                id: plain
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: line.bottom
                anchors.topMargin: 24
                enabled: !app.busy
                highlighted: true
                text: app.busy ? dTr("Asking...") : dTr("GET /get")
                onClicked: { app.fetch() }
            }

            // The same request, mapped: a class and a model rather than text.
            Button {
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: plain.bottom
                anchors.topMargin: 12
                enabled: !app.busy
                text: dTr("GET, mapped")
                onClicked: { app.fetchJson() }
            }'''
assert old in s
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)

print('reqapp patched')
