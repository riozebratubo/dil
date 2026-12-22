/* dilc_sqlite_api.h's table for the bundled engine: the dilc_sqlite3 library
 * (dil/third_party/sqlite), by SQLite's own names. */
#include "sqlite3.h"

#include "dilc_sqlite_api.h"

#define DILC_SQLITE_TABLE dilc_sqlite_bundled
#include "dilc_sqlite_engine.inc"
