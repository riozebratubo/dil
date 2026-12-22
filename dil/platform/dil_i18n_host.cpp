// dil::i18n's system language, from the platform.
//
// dil_i18n.cpp follows whatever list it is handed and knows no platform; this
// is the one place the two meet, so a test program that links the runtime's
// i18n alone -- and fakes the list -- pulls in no host code. Every host calls
// host_start() once, before the app's dil_main(): the list is read, followed
// if the app follows it, and watched from then on.

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_log.h"

namespace dil {
namespace i18n {
namespace {

void reread() { system_languages_changed(platform::system_locales()); }

} // namespace

void host_start()
{
    reread();
    std::string list;
    for (const std::string& t : system_languages())
        list += (list.empty() ? "" : ",") + t;
    log_info("i18n", "system languages %s; language %s", list.empty() ? "(none)" : list.c_str(),
             current_language()[0] ? current_language() : "(source)");
    platform::add_locale_listener(reread);
}

} // namespace i18n
} // namespace dil
