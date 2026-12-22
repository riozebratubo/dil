"""v9 stage 3, slice B1: handle types, creation, and container reads in the AST."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    Model,    // model<T>: rows a repeated block or a view is made from (v9); elem is T
};''', r'''    Model,    // model<T>: rows a repeated block or a view is made from (v9); elem is T
    Handle,   // an instance created while running, named by its type (v9): `Card`, or
              // `Item` for any; comp is the component, null for Item
};''')
a.rep(r'''    const EnumDecl*             en   = nullptr;   // Enum, once resolved
    const StructDecl*           st   = nullptr;   // Struct, once resolved
''', r'''    const EnumDecl*             en   = nullptr;   // Enum, once resolved
    const StructDecl*           st   = nullptr;   // Struct, once resolved
    const Component*            comp = nullptr;   // Handle: the component; null for Item
''')
a.rep(r'''    BlockProp,  // a property declared on the element a block makes: ref_elem is that
                // element, prop_index which of its block_props
};''', r'''    BlockProp,  // a property declared on the element a block makes: ref_elem is that
                // element, prop_index which of its block_props

    // v9 stage 3.
    Handle,     // through a handle, a[0]: ref_what 'v' valid, 'p' a property (handle_prop)
    Created,    // what was created into a container, ref_elem: ref_what 'n' count,
                // 'c' children
};''')
a.rep(r'''    ModelMethod,   // a model's: a ListModel's append ... clear, and get(i) on any model;
                   // object is the model
};''', r'''    ModelMethod,   // a model's: a ListModel's append ... clear, and get(i) on any model;
                   // object is the model
    Create,        // Card.create(container, { ... }, index): ref_elem is the container,
                   // type the handle
    HandleMethod,  // on a handle, object: ref_what 'd' destroy(), 'f' a function (func)
};''')
a.rep(r'''    const GlobalDecl* global      = nullptr;   // Ref::Global; prop_index says which property
    bool            coerced_image = false;     // a string literal accepted where an image was wanted
};''', r'''    const GlobalDecl* global      = nullptr;   // Ref::Global; prop_index says which property
    bool            coerced_image = false;     // a string literal accepted where an image was wanted
    const PropDecl* handle_prop   = nullptr;   // Ref::Handle 'p'
};''')
a.rep(r'''    BlockProp,  // a property of the element a block makes: elem, prop
};''', r'''    BlockProp,  // a property of the element a block makes: elem, prop
    HandleProp, // a property through a handle, target->a[0]: prop
    HandleParent, // `h.parent = container`: elem is the container
};''')
a.rep(r'''    std::vector<std::pair<int, int>> row_slots;
''', r'''    std::vector<std::pair<int, int>> row_slots;

    // v9 stage 3, on a container: what DIL creates into it -- the one component
    // type, or "" with `created_mixed` when more than one -- and the slot that
    // stands for the set of them, when a binding reads its count or children.
    bool        create_target = false;
    std::string created_type;
    bool        created_mixed = false;
    int         created_slot  = -1;
''')
a.save()

s = Patch('dil/compiler/dil_sema.h')
s.rep(r'''    bool is_model_rev = false;   // v9: a model's contents, as a revision: prop (a model<T>
                                 // property, polled) or elem (a ListModel, written here)
''', r'''    bool is_model_rev = false;   // v9: a model's contents, as a revision: prop (a model<T>
                                 // property, polled) or elem (a ListModel, written here)
    bool is_created   = false;   // v9: what was created into a container, elem: polled
''')
s.rep(r'''    std::vector<std::pair<const Element*, const PropSpec*>> poll_reads;
};''', r'''    std::vector<std::pair<const Element*, const PropSpec*>> poll_reads;
    std::vector<const Element*>                             created_reads;   // v9
};''')
s.save()

p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Struct: return a.name == b.name;
    case TypeKind::List:
    case TypeKind::Model:  return a.elem && b.elem && *a.elem == *b.elem;
    default:               return true;''', r'''    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Handle:
    case TypeKind::Struct: return a.name == b.name;
    case TypeKind::List:
    case TypeKind::Model:  return a.elem && b.elem && *a.elem == *b.elem;
    default:               return true;''')
p.rep(r'''    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Struct: return t.name;
    case TypeKind::List:   return "list<"''', r'''    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Handle:
    case TypeKind::Struct: return t.name;
    case TypeKind::List:   return "list<"''')
# `x as Card`, binding tighter than any other binary operator
p.rep(r'''    ExprPtr binary(int min_prec)
    {
        ExprPtr lhs = unary();
        for (;;)
        {
            if (peek().kind != Tok::Punct)
                return lhs;''', r'''    ExprPtr binary(int min_prec)
    {
        ExprPtr lhs = unary();
        for (;;)
        {
            // v9: `h as Card`, a handle typed; the type is a name.
            if (peek().kind == Tok::Ident && peek().text == "as" && min_prec <= 8)
            {
                const Loc loc = peek().loc;
                next();
                ExprPtr ty = make(ExprKind::Ident, peek().loc);
                ty->text   = expect_ident("a type after 'as'");
                ExprPtr e  = make(ExprKind::Binary, loc);
                e->op      = "as";
                e->a.push_back(std::move(lhs));
                e->a.push_back(std::move(ty));
                lhs = std::move(e);
                continue;
            }
            if (peek().kind != Tok::Punct)
                return lhs;''')
p.save()
print('ok')
