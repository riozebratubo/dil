// Where {cache}, {files} and {external} point, asked of the platform.
//
// A translation unit of its own, reached only from dil_net_req.cpp's dirs(),
// which is why an app that declares no request links no platform-directory
// code at all. Doing this from the host -- the obvious place, since that is
// where the activity is -- would have made every app pay for it, .req or no
// .req, and that is the one bargain DIL does not make.
//
// The answer is asked for once and kept; dil::net::req::set_dirs() overrides
// it outright, for a test, a tool, or an app that knows better.
//
// The three come from dil::platform (files_dir(),
// cache_dir(), external_dir()), which has a backend per platform: the activity
// on Android, %LOCALAPPDATA%\<app id> on Windows, the XDG directories elsewhere.
// `external` is the one that differs in kind: on Android it is storage the user
// can see and another app can read, and elsewhere there is no such place, so it
// is the same directory as {files} and nothing pretends otherwise.

#include "dil/net/dil_net_req.h"
#include "dil/platform/dil_platform.h"

namespace dil {
namespace net {
namespace req {
namespace detail {

bool platform_dirs(Dirs& out)
{
    out.files    = ::dil::platform::files_dir();
    out.cache    = ::dil::platform::cache_dir();
    out.external = ::dil::platform::external_dir();
    return !out.files.empty();
}

} // namespace detail
} // namespace req
} // namespace net
} // namespace dil
