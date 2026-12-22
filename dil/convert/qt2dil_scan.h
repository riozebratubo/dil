// qt2dil - a QML/JavaScript tokenizer and a structural scanner that keeps source ranges.
//
// dilc's own front end parses QML but keeps no ranges and normalizes its tokens, which is
// what a source-to-source converter cannot use: every transform here is a text edit against the
// original file, so comments, order and formatting survive. This scanner finds the QML
// structure -- elements, properties, bindings, handlers, functions -- with the offsets of each.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "qt2dil.h"

namespace qt2dil {

enum class QK
{
    End,
    Ident,
    Number,
    String,    // "..." or '...': source spelling
    Template,  // `...${}...`: source spelling
    Regex,     // /.../flags
    Punct,
};

struct QTok
{
    QK          kind = QK::End;
    std::string text;
    size_t      off  = 0;
    size_t      end  = 0;
    int         line = 1;     // 1-based
    int         col  = 1;     // 1-based, in bytes
};

// Comments are dropped; offsets are into the original text.
std::vector<QTok> lex_qml(const std::string& src);

struct QElement;

struct QMember
{
    enum Kind
    {
        Property,    // [default|required|readonly] property <type> <name> [: value]
        Assign,      // name: value        (dotted names too: anchors.fill, Layout.fillWidth)
        Handler,     // onClicked: ...     (also Keys.onPressed, Component.onCompleted)
        Function,    // function f(a, b) { ... }
        Signal,      // signal s(type a)
        Enum,        // enum E { ... }
        Id,          // id: name
        Child,       // an element inside the body: Foo { }   (also `Behavior on x { }`)
        Group,       // lowercase group: font { pixelSize: 3 }
        Component,   // component Name : Base { }
        Other,       // anything the scanner does not understand
    };
    Kind        kind = Other;
    size_t      b = 0, e = 0;            // the whole member
    int         line = 0;
    std::string name;                    // property/assign/handler/function/signal/enum/id name
    size_t      name_b = 0, name_e = 0;
    std::string type;                    // Property: the declared type
    size_t      type_b = 0, type_e = 0;
    std::vector<std::string> mods;       // default, required, readonly
    bool        has_value = false;
    size_t      val_b = 0, val_e = 0;    // the value expression (or block)
    bool        value_is_block = false;  // the value starts with `{`
    std::vector<std::unique_ptr<QElement>> elems;   // the value is an element, or an array of them (Child: one)
    bool        elems_in_array = false;
};

struct QElement
{
    std::string kind;        // "Rectangle", "Foo.Bar"; "" for a Group
    std::string on_prop;     // `Behavior on width {`: "width"
    size_t      b = 0, e = 0;            // from the kind to one past the `}`
    size_t      kind_b = 0, kind_e = 0;
    size_t      brace_b = 0;             // the `{`
    int         line = 0;
    std::vector<QMember> members;
    std::string id() const;              // the id: member's value, "" when none
};

struct QImport
{
    size_t      b = 0, e = 0;
    std::string module;      // "QtQuick.Controls" or a quoted path's text
    std::string version;
    std::string alias;       // `as X`
    bool        is_path = false;   // import "components" / import "x.js" as X
    int         line = 0;
};

struct QFile
{
    std::string          text;
    std::vector<QTok>    toks;
    std::vector<QImport> imports;
    std::vector<std::pair<size_t, size_t>> pragmas;   // ranges of `pragma ...` lines
    bool                 singleton = false;           // pragma Singleton
    std::unique_ptr<QElement> root;
    bool                 ok = false;
    std::string          error;
    int                  error_line = 0;
};

QFile scan_qml(const std::string& text);

// 1-based line of an offset.
int line_of(const QFile& f, size_t off);

// Source text of a range.
inline std::string slice(const QFile& f, size_t b, size_t e) { return f.text.substr(b, e - b); }

//-----------------------------------------------------------------------------
// Edits
//-----------------------------------------------------------------------------

struct Edit
{
    size_t      b = 0, e = 0;
    std::string text;
    int         prio = 0;        // a stub (higher) wins over a rule edit inside its range
    std::string rule;
};

// Where a piece of the edited text came from.
struct Seg
{
    size_t old_b, old_e, new_b, new_e;
    bool   edited;
};

// Applies the edits (dropping any that lie inside a higher-priority edit or overlap an earlier one),
// returns the new text and, in `map`, how its offsets relate to the old.
std::string apply_edits(const std::string& text, std::vector<Edit> edits, std::vector<Seg>* map = nullptr,
                        std::vector<Edit>* dropped = nullptr);

// An offset of the edited text, as an offset of the original (the start of the edit that holds it).
size_t old_offset(const std::vector<Seg>& map, size_t new_off);

// An offset from a 1-based line/column in `text`.
size_t offset_of(const std::string& text, int line, int col);

} // namespace qt2dil
