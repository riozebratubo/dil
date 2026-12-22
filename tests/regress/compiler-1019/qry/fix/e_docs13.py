D13 = [
(r"""enum          = "enum" Ident "{" enumValue { "," enumValue } [","] "}" ;
enumValue     = Ident [ "=" ["-"] Int ] ;""",
 r"""enum          = "enum" Ident "{" enumValue { ( "," | <line break> ) enumValue } [","] "}" ;
enumValue     = Ident [ "=" ["-"] Int ] ;            (* a whole number an int64 holds, no unit *)"""),
(r"""tableItem     = "column" colType Name { colAttr }
              | "source" ":" String
              | "force"
              | "unchecked" ;
colType       = "int" | "real" | "string" | "bool" | "bytes" ;
colAttr       = "key" | "null" | "default" | "readonly" ;""",
 r"""tableItem     = "column" colType Name { colAttr }    (* each attribute at most once *)
              | "unique" "(" Name { "," Name } ")"   (* a UNIQUE index over described columns *)
              | "source" ":" String
              | "force"
              | "unchecked" ;
colType       = "int" | "real" | "string" | "bool" | "bytes" ;
colAttr       = "key" | "null" | "default" | "readonly" | "unique" ;"""),
(r"""bind          = "{" Ident [ "." Ident ] [ ":" ( "int" | "text" ) ] "}" ;
hole          = "{{" expr "}}" ;
sqlText       = any text, where "\{" and "\}" are literal braces ;
```

Inside a hole, a fragment string may be written `'...'`, `"..."` or `\"...\"`. An SQL
quote inside a `'...'` fragment is `\'`.""",
 r"""bind          = "{" Ident [ "." Ident ] [ ":" ( "int" | "text" ) ] "}" ;   (* "{x:}" is an error *)
hole          = "{{" expr "}}" ;
sqlText       = any text, where "\{" and "\}" are literal braces ;
```

Inside a hole, a fragment string may be written `'...'`, `"..."` or `\"...\"`. An SQL
quote inside a `'...'` fragment is `\'`.

A string's escapes are `\n \t \r \0 \\ \" \' \{ \}`; **any other backslash stays** as the
SQL's own (`LIKE '%\_%'`). SQL text is written in `"..."` or `'...'`, never `` `...` ``.

Numbers: an `Int` anywhere is a whole number an int64 holds (`-9223372036854775808` to
`9223372036854775807`), read exactly. `? :` nests 64 deep at most, and an expression 128
operators deep.

`returning` takes no colon (as `where` and `set` take none)."""),
(r"""  where it goes.) A block inside a group can't be named any of these, and naming a top-level
  block after one only invites confusion.""",
 r"""  where it goes.) A block inside a group can't be named any of these, and naming a top-level
  block after one only invites confusion.
- C++'s keywords (C++20's list) cannot name an enum, an enum's value, a block, a group or a
  Database: each becomes a C++ name. Nor can `std`, `dil`, `DilQ_`, `name_of` or
  `from_name`, which the generated code uses itself.
- A block or an enum cannot be called `Row`, `Result`, `Done`, `id`, `desc`, `run`,
  `run_raw`, `run_async`, `run_async_`, `run_text` or `land`: every query's class declares
  those for itself. (`Q` is fine.)
- An `instance:` (or its `as` name) cannot be a property's name, or a property's name with
  `_` after it: the class holds the property in `<name>_`."""),
]
