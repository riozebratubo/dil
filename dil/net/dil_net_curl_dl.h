// libcurl through dlopen (on the Mac too): the Linux binary links only libc, libm, libdl,
// libpthread and librt, so libcurl is opened at run time and every function is the system header's own
// prototype (dil_dl.h), checked when this builds against the sysroot's curl/curl.h (7.74, the baseline).
//
// Functions newer than 7.74's baseline -- curl_multi_poll and curl_multi_wakeup came in 7.66 and 7.68 -- are
// optional: a machine with an older libcurl still works, with a slower wake-up for a cancelled request.
// Options added after 7.74 (CURLOPT_CAINFO_BLOB, 7.77) are not used at all; the code writes a file instead.
//
// Not part of the API.
#pragma once

#include "dil/support/dil_dl.h"

#include <curl/curl.h>

namespace dil {
namespace dl {

#define DIL_FNS_CURL(F, O)                                                                      \
    F(curl_global_init) F(curl_version_info) F(curl_easy_init) F(curl_easy_cleanup)             \
    F(curl_easy_setopt) F(curl_easy_getinfo) F(curl_easy_perform) F(curl_easy_strerror)         \
    F(curl_easy_send) F(curl_easy_recv) F(curl_slist_append) F(curl_slist_free_all)             \
    F(curl_multi_init) F(curl_multi_cleanup) F(curl_multi_add_handle)                           \
    F(curl_multi_remove_handle) F(curl_multi_perform) F(curl_multi_wait)                        \
    F(curl_multi_info_read) F(curl_share_init) F(curl_share_setopt) F(curl_share_cleanup)       \
    O(curl_multi_poll) O(curl_multi_wakeup) O(curl_global_sslset)
#if defined(__APPLE__)
// The Mac's own: in the dyld shared cache, not on disk since Big Sur, and found
// by name all the same.
DIL_DL_LIBRARY(Curl, DIL_FNS_CURL, "libcurl.4.dylib", "/usr/lib/libcurl.4.dylib")
#else
DIL_DL_LIBRARY(Curl, DIL_FNS_CURL, "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so")
#endif

} // namespace dl
} // namespace dil
