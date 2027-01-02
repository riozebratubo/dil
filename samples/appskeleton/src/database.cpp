#include "src/database.h"

#include "src/app_paths.h"
#include "src/log.h"

#include "dil/sql/dil_sql.h"

// Every statement lives in skeleton.qry, checked against its migration when
// dilc builds; this file opens the database and reports what failed.
#include "skeleton.qry.h"

namespace skeleton::database {

namespace {

dil::sql::Database g_db;
bool               g_tried = false;

void warn(const char* what, const std::string& detail)
{
    skeleton::log("db: %s: %s", what, detail.c_str());
}

bool ready()
{
    if (!g_db.is_open() && !g_tried)
        open();
    return g_db.is_open();
}

} // namespace

bool open_at(const std::string& path)
{
    g_tried = true;
    if (g_db.is_open())
        g_db.close();
    if (!g_db.open(path.c_str()))
    {
        warn("cannot open database", g_db.error());
        return false;
    }
    skeleton::log("db location: %s", path.c_str());
    // Creates what is missing; a file from an earlier run has it all.
    const auto m = qry::skeleton::migrate(g_db);
    if (!m.success)
        warn("could not create the tables", m.summary());
    return true;
}

bool open()
{
    if (g_db.is_open())
        return true;
    return open_at(app_paths::in_data_dir("appskeleton.db"));
}

int schema_version()
{
    if (!g_db.is_open())
        return 0;
    const auto r = qry::Schema::SchemaVersion().run(g_db);
    return r.success && r.scalar ? (int)*r.scalar : 0;
}

bool save_setting(const std::string& name, const std::string& value)
{
    if (!ready())
        return false;
    const auto r = qry::Settings::SaveSetting().set_name(name).set_value(value).run(g_db);
    if (r.success)
        return true;
    warn("save setting", name + " = '" + value + "': " + r.summary());
    return false;
}

bool setting(const std::string& name, std::string& out_value)
{
    out_value.clear();
    if (!ready())
        return false;
    const auto r = qry::Settings::GetSetting().set_name(name).run(g_db);
    if (!r.row)
        return false;
    out_value = r.row->value;
    return true;
}

std::unordered_map<std::string, std::string> settings_current_values()
{
    std::unordered_map<std::string, std::string> out;
    if (!ready())
        return out;
    for (auto& kv : qry::Settings::AllSettings().run(g_db).values)
        out[kv.first] = std::move(kv.second);
    return out;
}

} // namespace skeleton::database
