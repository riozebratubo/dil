D02 = [
(r"""A property the block declares replaces a used property of the same name. Two of the
block's own properties with one name is an error.""",
 r"""**A group's defaults stay its own.** A block of group G that is `use`d from outside G
(`use G.P`) brings its own lines, not G's `table:`, `database:` or `entity:`; a block of
the same group has those anyway. A group's `entity:` that reaches a block through a
sibling's `use` is still a default (a block that returns no rows ignores it).

A property the block declares replaces a used property of the same name. Two of the
block's own properties with one name is an error, and so are two used blocks that declare
one property with **different types** (declare it in the block to say which). A line
reached by two paths (Q uses Base and Mid, and Mid uses Base) is taken once."""),
(r"""**An id is never inherited.**""", r"""A block with no `query:` or `kind:` that no block uses is warned about: its lines are
checked only where it is used.

**An id is never inherited.**"""),
]
D06 = [
(r"""- A column whose name is a C++ keyword needs an alias too.""",
 r"""- A column whose name is a C++ keyword needs an alias too.
- **A compound SELECT** (`UNION`, `EXCEPT`, `INTERSECT` outside parentheses) that returns
  rows says every column's type with an alias: SQLite reports each column from the first
  SELECT only, so a type or a NULL another arm brings is invisible
  (`SELECT n AS "v:string?" FROM a UNION SELECT name FROM b`). `list T` and `map K -> V`
  name their types already.
- A column read through a **view with an outer join** in it is optional, whatever its
  base column says.
- An `on null` value has to be one the member's type takes (a whole number for a `real`
  is fine; a string for an `int` is an error)."""),
]
D11 = [
(r"""`INSERT ... SELECT`, no target, `DO UPDATE ... WHERE`, a `{bind}` after `ON CONFLICT`, or
a `{{ }}` hole.""",
 r"""`INSERT ... SELECT`, no target, `DO UPDATE ... WHERE`, a `{bind}` after `ON CONFLICT`, or
a `{{ }}` hole that can write more than one text. A hole with one text known at build
time (`INSERT INTO {{table}} ...`) is written in first, and the upsert is rewritten as if
it said the name. The rewritten pair runs as one on every path, whatever `returns:` says
(on 3.22 neither statement returns a row).

A migration that says `DEFAULT TRUE` or `DEFAULT FALSE` is refused here: 3.22 reads the
bare word as the text `'TRUE'`, newer engines as 1. Write `DEFAULT 1` / `DEFAULT 0`."""),
]
