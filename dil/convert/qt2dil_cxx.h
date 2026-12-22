// qt2dil - a C++ lexer and a moc-grade surface parser.
//
// No C++ compiler front end and no preprocessor: like Qt's own moc, this reads the
// shapes a Qt class declares itself with -- Q_OBJECT, Q_PROPERTY, signals, slots,
// Q_INVOKABLE, Q_ENUM, the registrations -- and ignores what it does not need.
#pragma once

#include <string>
#include <vector>

#include "qt2dil.h"

namespace qt2dil {

enum class CK
{
    End,
    Ident,
    Number,
    String,    // "..." or R"d(...)d"; `text` is the source spelling, quotes and prefix included
    Char,
    Punct,     // longest-match operator or punctuation, "::" "->" "<<=" ...
    Preproc,   // a whole directive line, continuations joined: "#include <QString>"
};

struct CTok
{
    CK          kind = CK::End;
    std::string text;
    size_t      off  = 0;     // byte offset of the first character
    size_t      end  = 0;     // one past the last
    int         line = 1;
};

// Tokenizes C++ source; comments are dropped (their text stays in the source, and offsets
// stay valid, so edits can be made against the original).
std::vector<CTok> lex_cxx(const std::string& src);

//-----------------------------------------------------------------------------
// The class surface
//-----------------------------------------------------------------------------

struct CParam
{
    std::string type;       // as written, qualifiers included: "const QString &"
    std::string name;
    std::string def;        // default value text, "" when none
};

enum class Access { Public, Protected, Private };

struct CMethod
{
    std::string         name;
    std::string         ret;          // return type text; "" for a constructor/destructor
    std::vector<CParam> params;
    Access              access     = Access::Public;
    bool                is_signal  = false;
    bool                is_slot    = false;
    bool                invokable  = false;   // Q_INVOKABLE
    bool                is_static  = false;
    bool                is_virtual = false;
    bool                is_const   = false;
    bool                is_override = false;
    bool                is_ctor    = false;
    bool                is_dtor    = false;
    bool                has_body   = false;   // defined inline in the class
    size_t              body_b     = 0;       // offsets of `{` and one past `}` in the file
    size_t              body_e     = 0;
    size_t              decl_b     = 0;       // the whole declaration: first token to past the `;` / body
    size_t              decl_e     = 0;
    int                 line       = 0;
};

struct CProperty
{
    std::string type, name, read, write, notify, reset, member;
    bool        constant = false, final = false, required = false;
    bool        bindable = false;
    int         line = 0;
};

struct CEnum
{
    std::string                                       name;
    bool                                              is_class = false;
    bool                                              exported = false;    // Q_ENUM / Q_ENUM_NS / Q_FLAG
    std::vector<std::pair<std::string, std::string>>  values;              // name, value text ("" when implicit)
    int                                               line = 0;
};

struct CField
{
    std::string type, name;
    Access      access = Access::Private;
    int         line   = 0;
    size_t      decl_b = 0, decl_e = 0;
};

struct CClass
{
    std::string              name;
    std::string              qualified;   // ns::Name
    std::string              ns;          // enclosing namespaces, joined by ::
    std::vector<std::string> bases;
    bool                     is_struct = false;
    bool                     q_object  = false;
    bool                     q_gadget  = false;
    bool                     qml_element   = false;
    bool                     qml_singleton = false;
    std::string              qml_name;     // QML_NAMED_ELEMENT(Name)
    std::string              file;         // relative to the input directory
    int                      line = 0;
    size_t                   body_b = 0, body_e = 0;   // offsets of `{` and `}`
    size_t                   head_b = 0;               // the `class` keyword
    size_t                   bases_b = 0, bases_e = 0; // the `: public QObject` text range, equal when none

    std::vector<CProperty>   props;
    std::vector<CMethod>     methods;
    std::vector<CEnum>       enums;
    std::vector<CField>      fields;

    bool derives_from(const std::string& base) const;
};

// A `qmlRegisterType<T>("uri", 1, 0, "Name")`, `setContextProperty("Name", &obj)` ...
struct CRegistration
{
    std::string kind;       // "type" | "singleton" | "uncreatable" | "context" | "metatype" | "qmlengine"
    std::string cls;        // the C++ type, when there is one
    std::string uri;
    std::string qml_name;   // the name QML sees it by
    std::string expr;       // for a context property: the value expression as written
    std::string file;
    int         line = 0;
};

struct CFileSurface
{
    std::string                file;
    std::vector<CClass>        classes;
    std::vector<CRegistration> registrations;
    std::vector<std::string>   includes;      // "src/app.h" and <QString>, as written
    bool                       ok = true;
    std::string                error;
    std::vector<CEnum>         enums;          // enums outside any class
};

// Parses one header or source file.
CFileSurface parse_surface(const std::string& src, const std::string& rel_path);

} // namespace qt2dil
