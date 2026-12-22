// What fetch.dil needs from the app, supplied for the preview.
//
// The preview does not compile the app's main.cpp -- that is EGL, JNI and a
// NativeActivity -- so app::state, which main.cpp defines, is defined here
// instead. dil_add_preview() picks up any <stem>.preview.cpp sitting beside its
// .dil, so nothing has to list this anywhere.
//
// The requests themselves need nothing from this file: dil::net is part of the
// runtime the preview links, backend and all, so a screen that fetches runs
// here exactly as it does on the phone -- the desktop's backend is WinHTTP and
// it really does fetch. The network shown in the toolbar is this machine's,
// and the preview panel's network buttons can say otherwise without anything
// being unplugged.

#include "fetch_app.h"

// The JSON page's model. The app compiles it as one of its own SOURCES; the
// preview builds no app code, so it is compiled here, into the same place as
// the screen that names it -- and `bind "app::slides()"` is read in a preview
// build too, since the panel cannot edit a model.
#include "fetch_json.cpp"

namespace app {

// State::dir defaults to ".", so a download and the file the upload page makes
// land beside the preview rather than in the app's internal storage, which is
// what main.cpp points it at.
State state;

} // namespace app
