SUITE = [
(r"""Q { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir != null ? dir : ''ASC'' }}" }
R { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir == null ? ''DESC'' : dir }}" }
S { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir ? dir : ''ASC'' }}" }' },""",
 r"""Q { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir != null ? dir : O.ASC }}" }
R { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir == null ? O.DESC : dir }}" }
S { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir ? dir : O.ASC }}" }
T { property string w: null  query: "SELECT id FROM t {{ w != null ? ''WHERE '' + w : '''' }}"  unchecked }' },"""),
(r"""    @{ name = 'good-qry-group-entity-through-use'; src = $pre + 'G { table: "t"  entity: native "app::Note"
  ByName { property string who  where "name = {who}" }
  CountMine { use ByName  query: "SELECT count(*) FROM t WHERE name = {who}"  returns: scalar int }""",
 r"""    @{ name = 'good-qry-group-entity-through-use'; src = $pre + 'G { table: "t"  entity: native "app::Note"
  Owner { property string who }
  ByName { property string who  where "name = {who}" }
  CountMine { use Owner  query: "SELECT count(*) FROM t WHERE name = {who}"  returns: scalar int }"""),
(r"""G { Q { query: "SELECT 2" } }' },""", r"""G { Q { id: gq  query: "SELECT 2" } }' },"""),
]
PARSER = [
(r'''                    else if (is_ident("unique"))   attr = &c.unique;''',
 r'''                    else if (is_ident("unique") && !next_is_punct("("))   attr = &c.unique;   // `unique (a, b)` is a line'''),
]
SEMA = [
(r'''                        dp_->error(e.loc, "`" + p.name + "` may be unset (`: null`), and a {{ }} writes its "
                                              "value -- unset, that is " +
                                              (p.type.kind == QType::Enum ? "the enum's value numbered 0"
                                               : p.type.kind == QType::String ? "an empty text" : "0") +
                                              ". Say what an unset one writes: `" + p.name + " != null ? " +
                                              p.name + " : '...'`");''',
 r'''                    {
                        const QryEnum* en = nullptr;
                        if (p.type.kind == QType::Enum && sc.enums)
                            for (const QryEnum& x : *sc.enums)
                                if (x.name == p.type.en)
                                    en = &x;
                        const std::string other =
                            en && !en->values.empty() ? en->name + "." + en->values[0].name
                            : p.type.kind == QType::String ? std::string("'...'")
                                                           : std::string("0");
                        dp_->error(e.loc, "`" + p.name + "` may be unset (`: null`), and a {{ }} writes its "
                                              "value -- unset, that is " +
                                              (p.type.kind == QType::Enum ? "the enum's value numbered 0"
                                               : p.type.kind == QType::String ? "an empty text" : "0") +
                                              ". Say what an unset one writes: `" + p.name + " != null ? " +
                                              p.name + " : " + other + "`");
                    }'''),
]
