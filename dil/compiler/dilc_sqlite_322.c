/* dilc_sqlite_api.h's table for Android 9's engine: SQLite 3.22.0 compiled
 * right here, the whole amalgamation in this one file, with every name it
 * exports renamed first (dilc_sqlite322_rename.h, written at configure time
 * from the amalgamation's own SQLITE_API lines -- see dil/compiler/CMakeLists.txt)
 * so that it never meets the bundled engine dilc also links. The -D list is
 * dil/sql/sqlite322_defines.txt, Android 9's own options. */
#include "dilc_sqlite322_rename.h"

#include "sqlite3.c"

#include "dilc_sqlite_api.h"

#define DILC_SQLITE_TABLE dilc_sqlite_android
#include "dilc_sqlite_engine.inc"
