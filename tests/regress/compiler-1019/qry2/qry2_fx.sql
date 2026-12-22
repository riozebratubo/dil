-- Fixture for the qry2 probes: a "real" schema a described table is compared
-- with. score may be NULL, slug has a UNIQUE index, created has a DEFAULT.
CREATE TABLE things(
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    score REAL,
    slug TEXT NOT NULL,
    created TEXT DEFAULT CURRENT_TIMESTAMP
);
CREATE UNIQUE INDEX things_slug ON things(slug);
