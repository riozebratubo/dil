// Notify/Work probe: the app's entry. The hooks go in before run(), so a tap
// that launched the app, a download that finished while it was closed and a
// push that arrived meanwhile are all handed over on the first frames.

#include "dil/app/dil_app.h"

#include "notifywork.dil.h"
#include "notifywork_app.h"

namespace app {
State state;
}

int dil_main(dil::Application& app)
{
    app::log("ui ", "started");

    dil::notify::set_tap_hook([](const dil::notify::Tap& t) {
        app::log("ui ", "tapped #" + std::to_string(t.id) + " (" + t.source + "): " + t.payload);
    });
    dil::work::set_download_hook([](const dil::work::DownloadStatus& s) {
        app::log("ui ", "download #" + std::to_string(s.id) + " " + app::state_name(s.state) + " -> " + s.path +
                            (s.error.empty() ? "" : " (" + s.error + ")"));
    });
#if DIL_FEATURE_PUSH
    dil::push::set_token_hook([](const std::string& token) {
        app::state.token = token;
        app::log("ui ", "push token " + token.substr(0, 16) + "...");
    });
    dil::push::set_message_hook([](const dil::push::Message& m) {
        std::string data;
        for (const auto& kv : m.data)
            data += kv.first + "=" + kv.second + " ";
        app::log("ui ", "push " + m.id + " '" + m.title + "' " + data);
    });
#endif

    return app.run<ui::NotifyWork>();
}
