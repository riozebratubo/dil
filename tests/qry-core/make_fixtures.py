"""The schemas qry-error-test.ps1 compares `table` descriptions with.

    python make_fixtures.py <outdir>

writes into <outdir>: fx_ok.db (a real database, user_version 7), fx_ok.sql
(the same schema as a script), fx_bad.sql (a script that does not run) and
notadb.db (a file that is not a database at all).
"""
import os
import sqlite3
import sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)

SCHEMA = """
CREATE TABLE things(
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    score REAL,
    raw BLOB,
    loose
);
"""

db_path = os.path.join(out, "fx_ok.db")
if os.path.exists(db_path):
    os.remove(db_path)
db = sqlite3.connect(db_path)
db.executescript(SCHEMA)
db.execute("PRAGMA user_version = 7")
db.commit()
db.close()

with open(os.path.join(out, "fx_ok.sql"), "w") as f:
    f.write(SCHEMA)
# A UNIQUE index a described table copies, for `conflict:` (dilc review 2026-10-19).
with open(os.path.join(out, "fx_unique.sql"), "w") as f:
    f.write("CREATE TABLE things(id INTEGER PRIMARY KEY, name TEXT NOT NULL, slug TEXT,"
            " a TEXT, b TEXT);\nCREATE UNIQUE INDEX things_slug ON things(slug);\n")
with open(os.path.join(out, "fx_bad.sql"), "w") as f:
    f.write("CREATE TABLE nonsense(\n")
with open(os.path.join(out, "notadb.db"), "w") as f:
    f.write("this is not a database, however long it is made to run on\n" * 8)

print("fixtures in", out)
