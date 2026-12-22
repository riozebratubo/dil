"""Dilc learns Clipboard.hasImage / image / files and
setImage / saveImage / setFiles. Kept as the record of the edit; run once from
the repo root."""
import sys

def patch(path, pairs):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        if s.count(a) != 1:
            sys.exit(f'{path}: {s.count(a)} matches for {a[:70]!r}')
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8', newline='').write(s)

patch('dil/compiler/dil_ast.h', [
('''    // Clipboard
    ClipboardSetText,
''', '''    // Clipboard
    ClipboardSetText,
    // ...beyond text (dil_clipboard_rich.cpp)
    ClipboardSetImage, ClipboardSaveImage, ClipboardSetFiles,
'''),
])

patch('dil/compiler/dil_sema.cpp', [
('''    const char* read;      // the C++ that reads it
    const char* version;   // the counter a component compares against
};''', '''    const char* read;      // the C++ that reads it
    const char* version;   // the counter a component compares against
    TypeKind    elem = TypeKind::Unknown;   // a List's element (Clipboard.files)
};

// The fact's type as a .dil sees it.
Type platform_type(const PlatformProp& p)
{
    return p.type == TypeKind::List ? Type::list_of(Type(p.elem)) : Type(p.type);
}'''),
('''    { "Clipboard", "text", TypeKind::String, false, "dil::clipboard::text()", "dil::clipboard::version()" },
''', '''    { "Clipboard", "text", TypeKind::String, false, "dil::clipboard::text()", "dil::clipboard::version()" },
    // Beyond text: a picture, as an image:// name an Image shows, and a file list.
    { "Clipboard", "hasImage", TypeKind::Bool,   false, "dil::clipboard::has_image()", "dil::clipboard::version()" },
    { "Clipboard", "image",    TypeKind::String, false, "dil::clipboard::image()",     "dil::clipboard::version()" },
    { "Clipboard", "files",    TypeKind::List,   false, "dil::clipboard::files()",     "dil::clipboard::version()",
      TypeKind::String },
'''),
('''            note_platform_read(*env.platform_reads, row);
            e.ref        = Ref::Platform;
            e.prop_index = row;
            return e.type = Type(p.type);
        }
        e.ref        = Ref::Platform;
        e.prop_index = row;
        if (env.slot && env.info)
            env.slot->deps.push_back(platform_slot(*env.info, row));
        return e.type = Type(p.type);''', '''            note_platform_read(*env.platform_reads, row);
            e.ref        = Ref::Platform;
            e.prop_index = row;
            return e.type = platform_type(p);
        }
        e.ref        = Ref::Platform;
        e.prop_index = row;
        if (env.slot && env.info)
            env.slot->deps.push_back(platform_slot(*env.info, row));
        return e.type = platform_type(p);'''),
('''        static const BuiltinName kClipboard[] = {
            { "setText", Builtin::ClipboardSetText },
        };''', '''        static const BuiltinName kClipboard[] = {
            { "setText", Builtin::ClipboardSetText },
            { "setImage", Builtin::ClipboardSetImage },
            { "saveImage", Builtin::ClipboardSaveImage },
            { "setFiles", Builtin::ClipboardSetFiles },
        };'''),
('''        case Builtin::OpenUrlExternally:
        case Builtin::ClipboardSetText:
        {
            builtin_args(e, env, what, 1, 1, Type::String);''', '''        // A picture or files onto the clipboard, or the picture into a file:
        // each says whether it happened.
        case Builtin::ClipboardSetImage:
        case Builtin::ClipboardSaveImage:
        case Builtin::ClipboardSetFiles:
        {
            builtin_args(e, env, what, 1, 1,
                         id == Builtin::ClipboardSetFiles ? Type::list_of(Type(TypeKind::String)) : Type(Type::String));
            if (env.fn >= 0)
                wrote(env, "calls '" + what + "()'");
            else if (env.slot)
                d_.error(e.loc, "'" + what + "' changes something outside the screen, so it "
                                "belongs in a handler rather than a binding");
            return e.type = Type::Bool;
        }

        case Builtin::OpenUrlExternally:
        case Builtin::ClipboardSetText:
        {
            builtin_args(e, env, what, 1, 1, Type::String);'''),
])

patch('dil/compiler/dil_emit.cpp', [
('''        case Builtin::ClipboardSetText:
            return "dil::clipboard::set_text(" + arg(0) + ")";''', '''        case Builtin::ClipboardSetText:
            return "dil::clipboard::set_text(" + arg(0) + ")";
        case Builtin::ClipboardSetImage:
            return "dil::clipboard::set_image(" + arg(0) + ")";
        case Builtin::ClipboardSaveImage:
            return "dil::clipboard::save_image(" + arg(0) + ")";
        case Builtin::ClipboardSetFiles:
            return "dil::clipboard::set_files(" + arg(0) + ")";'''),
])
print('patched')
