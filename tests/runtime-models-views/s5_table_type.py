"""v9 stage 5, slice D: `property table<Cell> sheet`, a dil::TableModel<Cell>
app code owns, as a TableView's model. Its columns are its own; a delegate
reads the cell as model.<field> and modelData, and display when a cell is a
single value."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

# ---- AST ----------------------------------------------------------------------
a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    Model,    // model<T>: rows a repeated block or a view is made from (v9); elem is T''', r'''    Model,    // model<T>: rows a repeated block or a view is made from (v9); elem is T
    Table,    // table<T>: rows and columns of T a TableView shows (v9 stage 5); elem is T''')
a.rep(r'''    static Type model_of(const Type& row);''', r'''    static Type model_of(const Type& row);
    static Type table_of(const Type& cell);''')
a.rep(r'''    int              cell_slot     = -1;''', r'''    int              cell_slot     = -1;
    bool             table_cells   = false;   // a table block over a table<T>: its rows are cells''')
a.save()

# ---- parser -------------------------------------------------------------------
p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''Type Type::model_of(const Type& row)
{
    Type t(TypeKind::Model);
    t.elem = std::make_shared<const Type>(row);
    return t;
}''', r'''Type Type::model_of(const Type& row)
{
    Type t(TypeKind::Model);
    t.elem = std::make_shared<const Type>(row);
    return t;
}

Type Type::table_of(const Type& cell)
{
    Type t(TypeKind::Table);
    t.elem = std::make_shared<const Type>(cell);
    return t;
}''')
p.rep(r'''    case TypeKind::List:
    case TypeKind::Model:  return a.elem && b.elem && *a.elem == *b.elem;''', r'''    case TypeKind::List:
    case TypeKind::Model:
    case TypeKind::Table:  return a.elem && b.elem && *a.elem == *b.elem;''')
p.rep(r'''    case TypeKind::Model:  return "model<" + (t.elem ? type_name(*t.elem) : std::string("?")) + ">";''', r'''    case TypeKind::Model:  return "model<" + (t.elem ? type_name(*t.elem) : std::string("?")) + ">";
    case TypeKind::Table:  return "table<" + (t.elem ? type_name(*t.elem) : std::string("?")) + ">";''')
p.rep(r'''        if (n == "model" && accept_punct("<"))
        {
            const Type row = parse_type("a model's row type");
            expect_punct(">");
            return Type::model_of(row);
        }''', r'''        if (n == "model" && accept_punct("<"))
        {
            const Type row = parse_type("a model's row type");
            expect_punct(">");
            return Type::model_of(row);
        }
        // table<Cell>: rows and columns app code supplies, as a dil::TableModel<Cell>.
        if (n == "table" && accept_punct("<"))
        {
            const Type cell = parse_type("a table's cell type");
            expect_punct(">");
            return Type::table_of(cell);
        }''')
p.save()

# ---- sema ---------------------------------------------------------------------
s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''        if (t.kind == TypeKind::Model)
        {
            Type row = t.elem ? *t.elem : Type::Unknown;
            resolve(row, loc);
            if (row.kind == TypeKind::List || row.kind == TypeKind::Model)
            {
                d_.error(loc, "a model's row is a struct or a single value, not a " +
                              type_name(row));
                row = Type::Unknown;
            }
            t = row.kind == TypeKind::Unknown ? Type::Unknown : Type::model_of(row);''', r'''        if (t.kind == TypeKind::Table)
        {
            Type cell = t.elem ? *t.elem : Type::Unknown;
            resolve(cell, loc);
            if (cell.kind == TypeKind::List || cell.kind == TypeKind::Model || cell.kind == TypeKind::Table)
            {
                d_.error(loc, "a table's cell is a struct or a single value, not a " + type_name(cell));
                cell = Type::Unknown;
            }
            t = cell.kind == TypeKind::Unknown ? Type::Unknown : Type::table_of(cell);
            return;
        }
        if (t.kind == TypeKind::Model)
        {
            Type row = t.elem ? *t.elem : Type::Unknown;
            resolve(row, loc);
            if (row.kind == TypeKind::List || row.kind == TypeKind::Model)
            {
                d_.error(loc, "a model's row is a struct or a single value, not a " +
                              type_name(row));
                row = Type::Unknown;
            }
            t = row.kind == TypeKind::Unknown ? Type::Unknown : Type::model_of(row);''')
s.rep(r'''        if (t.kind == TypeKind::Model)
            return true;
        return t.kind == TypeKind::List && t.elem && holds_model(*t.elem);''', r'''        if (t.kind == TypeKind::Model || t.kind == TypeKind::Table)
            return true;
        return t.kind == TypeKind::List && t.elem && holds_model(*t.elem);''')
s.rep(r'''            if (p.type.kind == TypeKind::Model && p.init)
                d_.error(p.init->loc, "a model<T> property starts empty and is given its model by "
                                      "C++, with set_" + p.name + "(), or by `bind`");''', r'''            if ((p.type.kind == TypeKind::Model || p.type.kind == TypeKind::Table) && p.init)
                d_.error(p.init->loc, "a " + std::string(p.type.kind == TypeKind::Table ? "table" : "model") +
                                      "<T> property starts empty and is given its model by "
                                      "C++, with set_" + p.name + "(), or by `bind`");''')
s.rep(r'''                if (p->type.kind == TypeKind::Struct || p->type.kind == TypeKind::List ||
                    p->type.kind == TypeKind::Model)''', r'''                if (p->type.kind == TypeKind::Struct || p->type.kind == TypeKind::List ||
                    p->type.kind == TypeKind::Model || p->type.kind == TypeKind::Table)''')
s.rep(r'''            if (p.is_alias || p.type.kind != TypeKind::Model)
                continue;
            Slot s;
            s.index        = (int)info.slots.size();
            s.is_model_rev = true;''', r'''            if (p.is_alias || (p.type.kind != TypeKind::Model && p.type.kind != TypeKind::Table))
                continue;
            Slot s;
            s.index        = (int)info.slots.size();
            s.is_model_rev = true;''')
s.rep(r'''        if (t.kind == TypeKind::Model && t.elem)
        {
            rep.model_kind = 'm';
            rep.row_type   = *t.elem;
            if (m.ref == Ref::ModelElem && m.ref_elem && m.ref_elem->kind == "DelegateModel")
                rep.dm_model = const_cast<Element*>(m.ref_elem);
            return;
        }''', r'''        if (t.kind == TypeKind::Model && t.elem)
        {
            rep.model_kind = 'm';
            rep.row_type   = *t.elem;
            if (m.ref == Ref::ModelElem && m.ref_elem && m.ref_elem->kind == "DelegateModel")
                rep.dm_model = const_cast<Element*>(m.ref_elem);
            return;
        }
        // v9 stage 5: a table<T> is followed as a model is, a row at a time,
        // and each copy reads its cell.
        if (t.kind == TypeKind::Table && t.elem)
        {
            if (!rep.in_view || !rep.parent || rep.parent->kind != "TableView")
            {
                d_.error(m.loc, "a " + type_name(t) + " is a TableView's model");
                return;
            }
            rep.model_kind  = 'm';
            rep.row_type    = *t.elem;
            rep.table_cells = true;
            return;
        }''')
s.rep(r'''            if (rt.kind == TypeKind::Struct && rt.st)
            {
                if (!e->table_columns_given)''', r'''            if (blk->table_cells)
            {
                if (e->table_columns_given)
                    d_.error(e->table_columns_loc, "a table<T>'s columns are its own; 'columns' names fields "
                                                   "of a model's rows");
            }
            else if (rt.kind == TypeKind::Struct && rt.st)
            {
                if (!e->table_columns_given)''')
s.rep(r'''        const char what = e.text == "row" ? 'r' : e.text == "column" ? 'c' : 'd';''', r'''        const char what = e.text == "row" ? 'r' : e.text == "column" ? 'c' : 'd';
        if (what == 'd' && blk.table_cells && blk.row_type.kind == TypeKind::Struct)
        {
            d_.error(e.loc, "a cell of " + blk.row_type.name + " is read by its fields, as in model." +
                            (blk.row_type.st && !blk.row_type.st->fields.empty() ? blk.row_type.st->fields[0].name
                                                                                 : std::string("value")) +
                            "; display is a single value's text");
            return e.type = Type::Unknown;
        }''')
s.rep(r'''        if (bt.kind == TypeKind::Model)
        {
            if (e.text == "count")
                return model_count(e, env);''', r'''        if (bt.kind == TypeKind::Table)
        {
            d_.error(e.loc, "a table<T> is read through the TableView that shows it: its rows and columns");
            return e.type = Type::Unknown;
        }
        if (bt.kind == TypeKind::Model)
        {
            if (e.text == "count")
                return model_count(e, env);''')
s.save()

# ---- emit ---------------------------------------------------------------------
e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''    case TypeKind::Model:  return "dil::Model<" + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">*";''', r'''    case TypeKind::Model:  return "dil::Model<" + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">*";
    case TypeKind::Table:  return "dil::TableModel<" + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">*";''')
e.rep(r'''    case TypeKind::Model:  return "modelof_" + (t.elem ? mangle(*t.elem) : std::string("x"));''', r'''    case TypeKind::Model:  return "modelof_" + (t.elem ? mangle(*t.elem) : std::string("x"));
    case TypeKind::Table:  return "tableof_" + (t.elem ? mangle(*t.elem) : std::string("x"));''')
e.rep(r'''    case TypeKind::Model: return " = nullptr";''', r'''    case TypeKind::Model: return " = nullptr";
    case TypeKind::Table: return " = nullptr";''')
e.rep(r'''        for (const PropDecl& p : info.comp->props)
            if (p.type.kind == TypeKind::Model)
                return true;''', r'''        for (const PropDecl& p : info.comp->props)
            if (p.type.kind == TypeKind::Model || p.type.kind == TypeKind::Table)
                return true;''')
e.rep(r'''            if (!p.bind_native.empty() && p.type.kind != TypeKind::Model)
                any_bind = true;''', r'''            if (!p.bind_native.empty() && p.type.kind != TypeKind::Model && p.type.kind != TypeKind::Table)
                any_bind = true;''')
e.rep(r'''            if (p.bind_native.empty() || p.type.kind != TypeKind::Model)
                continue;
            o << "    { " << cxx_type(p.type) << " const v_ = (" << p.bind_native << ");\n"''', r'''            if (p.bind_native.empty() || (p.type.kind != TypeKind::Model && p.type.kind != TypeKind::Table))
                continue;
            o << "    { " << cxx_type(p.type) << " const v_ = (" << p.bind_native << ");\n"''')
e.rep(r'''            if (p.bind_native.empty() || p.type.kind == TypeKind::Model)
                continue;''', r'''            if (p.bind_native.empty() || p.type.kind == TypeKind::Model || p.type.kind == TypeKind::Table)
                continue;''')
# the cell, where a row is read
e.rep(r'''        case Ref::ModelRow:
            return k.scope(e.ref_elem->owning_repeat) + "dil_row" +
                   std::to_string(e.ref_elem->repeat_index) + "_(" + k.copy_of(e.ref_elem) + "i_)";''', r'''        case Ref::ModelRow:
            if (e.ref_elem->table_cells)
                return k.scope(e.ref_elem->owning_repeat) + "dil_cell" + std::to_string(e.ref_elem->repeat_index) +
                       "_(" + k.copy_of(e.ref_elem) + "i_, " + k.copy_of(e.ref_elem) + "col_)";
            return k.scope(e.ref_elem->owning_repeat) + "dil_row" +
                   std::to_string(e.ref_elem->repeat_index) + "_(" + k.copy_of(e.ref_elem) + "i_)";''')
e.rep(r'''            const std::string row = k.scope(blk.owning_repeat) + "dil_row" + std::to_string(blk.repeat_index) +
                                    "_(" + copy + "i_)";''', r'''            const std::string row = blk.table_cells
                ? k.scope(blk.owning_repeat) + "dil_cell" + std::to_string(blk.repeat_index) + "_(" + copy + "i_, " +
                      copy + "col_)"
                : k.scope(blk.owning_repeat) + "dil_row" + std::to_string(blk.repeat_index) + "_(" + copy + "i_)";''')
e.rep(r'''                o << ind << "const " << row_type_cxx(*rep) << "& dil_row" << n << "_(int i) const\n"
                  << ind << "{\n"
                  << ind << "    return dil::row_at(static_cast<const dil::Model<" << row_type_cxx(*rep)
                  << ">*>(rep" << n << "_q_.model()), i);\n"
                  << ind << "}\n"
                  << ind << "void dil_rep" << n << "_apply_();\n";''', r'''                if (rep->table_cells)
                    o << ind << "const " << row_type_cxx(*rep) << "& dil_cell" << n << "_(int r, int c) const\n"
                      << ind << "{\n"
                      << ind << "    return dil::cell_at(static_cast<const dil::TableModel<" << row_type_cxx(*rep)
                      << ">*>(rep" << n << "_q_.model()), r, c);\n"
                      << ind << "}\n";
                else
                    o << ind << "const " << row_type_cxx(*rep) << "& dil_row" << n << "_(int i) const\n"
                      << ind << "{\n"
                      << ind << "    return dil::row_at(static_cast<const dil::Model<" << row_type_cxx(*rep)
                      << ">*>(rep" << n << "_q_.model()), i);\n"
                      << ind << "}\n";
                o << ind << "void dil_rep" << n << "_apply_();\n";''')
e.rep(r'''                 "    const int dil_rows_ = dil::count_of(static_cast<const dil::Model<" << row << ">*>("
              << vec << "q_.model()));\n"
              << (rep.parent->kind == "HorizontalHeaderView"''', r'''              << (rep.table_cells
                      ? "    const int dil_rows_ = " + vec + "q_.model() ? " + vec + "q_.model()->count() : 0;\n"
                      : "    const int dil_rows_ = dil::count_of(static_cast<const dil::Model<" + row + ">*>(" + vec +
                            "q_.model()));\n")
              << (rep.table_cells
                      ? "    " + rep.parent->var + ".model_ops(ops_.data(), ops_.size(), dil_rows_);\n"
                        "    " + rep.parent->var + ".set_columns(dil::column_count_of(static_cast<const dil::TableModel<" +
                            row + ">*>(" + vec + "q_.model())));\n"
                  : rep.parent->kind == "HorizontalHeaderView"''')
e.rep(r'''        const std::string count = follows_model(rep)
            ? "dil::count_of(static_cast<const dil::Model<" + row_type_cxx(rep) + ">*>(s->" + vec + "q_.model()))"
            : "s->dil_rep" + n + "_n_";
        const std::string cols = view.kind == "TableView"
            ? std::to_string(view.table_fields.empty() ? 1 : view.table_fields.size())
            : std::string("1");''', r'''        const std::string count = rep.table_cells
            ? "(s->" + vec + "q_.model() ? s->" + vec + "q_.model()->count() : 0)"
            : follows_model(rep)
            ? "dil::count_of(static_cast<const dil::Model<" + row_type_cxx(rep) + ">*>(s->" + vec + "q_.model()))"
            : "s->dil_rep" + n + "_n_";
        const std::string cols = rep.table_cells
            ? "dil::column_count_of(static_cast<const dil::TableModel<" + row_type_cxx(rep) + ">*>(s->" + vec +
                  "q_.model()))"
            : view.kind == "TableView"
            ? std::to_string(view.table_fields.empty() ? 1 : view.table_fields.size())
            : std::string("1");''')
e.save()
print('ok')
