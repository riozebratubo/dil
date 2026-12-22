SEMA = [
(r'''        // Two Databases that keep their version in PRAGMA user_version: on one
        // file they share the count, and the second's migrations are skipped
        // as "already there" (dilc review 2026-10-19). Said for the second one
        // this file declares; different files are fine.
        {
            std::string first;
            for (const std::shared_ptr<QryFile>& c : opt_.context)
                for (const QryDatabase& db : c->databases)
                    if (first.empty() && db.has_id && !db.versions_table.set && !db.migrations.empty())
                        first = db.id;
            for (const QryDatabase& db : f_.databases)
            {
                if (!db.has_id || db.versions_table.set || db.migrations.empty())
                    continue;
                if (first.empty())
                    first = db.id;
                else
                    dp_->warn(db.loc, "the Databases " + first + " and " + db.id + " both keep their version "
                                      "in PRAGMA user_version: opened on one file they would share the count "
                                      "(give one `versions: table \"...\"`); on two files this is fine");
            }
        }
''', r'''        // Two Databases keeping their version in PRAGMA user_version share the
        // count only when they open one file -- and a .qry never says which
        // file a Database opens (the app hands in the connection, or calls
        // open(path) at run time). With nothing to tell, nothing is said: a
        // warning for every two Databases was a false positive on the usual
        // one-file-each shape (dilc review 2026-10-19, lead's decision).
'''),
]
SUITE = [
(r"""    @{ name = 'good-qry-two-user-version-dbs-warn'; bare = $true; src = 'Database { id: a  Migration { version: 1; sql: "CREATE TABLE x(i)" } }
Database { id: b  Migration { version: 1; sql: "CREATE TABLE y(i)" } }
Q { database: a  query: "SELECT i FROM x" }';
       warn = 'both keep their version in PRAGMA user_version' }""",
 r"""    # Two user_version Databases: a .qry never says which file a Database opens,
    # so dilc cannot see two on one file and says nothing (the qry_async /
    # qry_element / qry_fk shapes: each on its own file).
    @{ name = 'good-qry-two-user-version-dbs-quiet'; bare = $true; src = 'Database { id: a  Migration { version: 1; sql: "CREATE TABLE x(i)" } }
Database { id: b  Migration { version: 1; sql: "CREATE TABLE y(i)" } }
Q { database: a  query: "SELECT i FROM x" }';
       quiet = 'user_version' },
    @{ name = 'good-qry-two-dbs-per-thread-quiet'; bare = $true; src = 'Database { id: store  connection: per_thread
  Migration { version: 1; sql: "CREATE TABLE notes(id INTEGER PRIMARY KEY, body TEXT)" } }
Database { id: plain  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY)" } }
Database { id: other  Migration { version: 1; sql: "CREATE TABLE u(id INTEGER PRIMARY KEY)" } }
A { database: store  kind: select  table: "notes" }
B { database: plain  kind: select  table: "t" }';
       quiet = 'warning' }"""),
]
