#include "qry_app.h"

#include "notes.qry.h"

#include <cstdlib>

namespace app {

namespace {

// The desktop's answer, for the preview: main.cpp replaces it on the phone.
std::string default_dir()
{
    const char* t = getenv("TEMP");
    if (!t || !*t)
        t = getenv("TMPDIR");
    return t && *t ? t : ".";
}

} // namespace

std::string dir = default_dir();

std::string open_notes()
{
    const auto opened = qry::notes::open((dir + "/qry-sample.db").c_str());
    if (!opened.success)
        return opened.summary();
    const auto migrated = qry::notes::migrate();
    return migrated.success ? std::string() : migrated.summary();
}

} // namespace app
