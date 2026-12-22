import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/compiler/dil_emit.cpp')
p.rep(r'''                    o << "\nvoid " << cls << "::h" << h.index << "_(" << handler_params(h) << ")\n{\n"
                         "    Rep" << rep->repeat_index << "& self = *static_cast<Rep"
                      << rep->repeat_index << "*>(self_);\n"
                         "    const dil::Ctx& c = *self.ctx_;   // handlers only run inside build()\n"
                         "    (void)c;\n"
                      << unused_params(h);
                    const Ek in_handler{ "self.", false, "self.o_->", rep };
                    if (h.is_native)
                    {
                        element_refs(o, info, "self.", "");
                        native_body(o, h.native, h.native_line);
                    }''', r'''                    o << "\nvoid " << cls << "::h" << h.index << "_(" << handler_params(h) << ")\n{\n";
                    const Ek in_handler{ "self.", false, "self.o_->", rep };
                    if (h.is_native)
                    {
                        // C++ in a copy sees what C++ anywhere in the component
                        // sees -- `self` is the component, every element by its
                        // id -- with the copy's own elements, its index and its
                        // row taken from the copy.
                        o << "    Rep" << rep->repeat_index << "& copy_ = *static_cast<Rep"
                          << rep->repeat_index << "*>(self_);\n"
                             "    [[maybe_unused]] " << c.name << "& self = *copy_.o_;\n"
                             "    const dil::Ctx& c = *copy_.ctx_;   // handlers only run inside build()\n"
                             "    (void)c;\n"
                          << unused_params(h);
                        for (const Element* x : info.elements)
                            if (!x->id.empty() && !x->pseudo && (!x->owning_repeat || x->owning_repeat == rep))
                                o << "    [[maybe_unused]] " << element_type(*x) << "& " << x->id << " = "
                                  << (x->owning_repeat ? "copy_." : "self.") << x->var << ";\n";
                        if (!rep->repeat_var.empty())
                            o << "    [[maybe_unused]] const int " << rep->repeat_var << " = copy_.i_;\n";
                        if (follows_model(*rep) && !rep->repeat_row.empty())
                            o << "    [[maybe_unused]] const " << row_type_cxx(*rep) << "& " << rep->repeat_row
                              << " = self.dil_row" << rep->repeat_index << "_(copy_.i_);\n";
                        native_body(o, h.native, h.native_line);
                    }''')
p.rep(r'''                    else
                    {
                        block(o, h.body.stmts, h.body, in_handler, info, 1);
                    }
                    o << "}\n";
                }

            // ---- the loop variable ----''', r'''                    else
                    {
                        o << "    Rep" << rep->repeat_index << "& self = *static_cast<Rep"
                          << rep->repeat_index << "*>(self_);\n"
                             "    const dil::Ctx& c = *self.ctx_;   // handlers only run inside build()\n"
                             "    (void)c;\n"
                          << unused_params(h);
                        block(o, h.body.stmts, h.body, in_handler, info, 1);
                    }
                    o << "}\n";
                }

            // ---- the loop variable ----''')
p.save()

d = Patch('dil/README.md')
d.rep(r'''- A native handler inside a repeated block cannot name elements by their ids;
  call a native function of the component instead.
''', r'''''')
d.rep(r'''row's `name`, and `required property int index` the index. A Repeater with an
id has `count`, how many copies there are.''', r'''row's `name`, and `required property int index` the index. A Repeater with an
id has `count`, how many copies there are.

A native handler inside a block sees what one outside sees -- `self` is the
component, and elements by their ids, the copy's own included -- and the
copy's index and row by the names the block gives them.''')
d.save()
