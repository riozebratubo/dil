// qt2dil - the compatibility headers, as carried in the executable (see CMakeLists.txt).
#include "qt2dil.h"

namespace qt2dil {

namespace {

const char kCompat[] =
#include "qt2dil_compat_data.inc"
    ;

const char kCompatSql[] =
#include "qt2dil_compat_sql_data.inc"
    ;

} // namespace

// qt2dil_compat.h for a project whose log lines carry `tag`.
std::string compat_header(const std::string& tag)
{
    return replace_all(kCompat, "@DIL_COMPAT_LOG_TAG@", tag);
}

// qt2dil_compat_sql.h: the QSql* calls over dil::sql.
std::string compat_sql_header()
{
    return kCompatSql;
}

} // namespace qt2dil
