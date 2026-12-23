// DIL compiler: recursive-descent parser.
#pragma once

#include <vector>

#include "dil_ast.h"
#include "dil_lexer.h"

namespace dilc {

// How deep a file may nest, and how long one chain in it may be, before the
// parser refuses it -- in words, where there used to be a stack overflow.
//
// Nesting is one thing inside another: parentheses, a call's arguments, a
// block in a block, an element in an element. The C++ written for it nests
// the same way, and a C++ compiler takes a couple of hundred levels of
// brackets (clang: 256), so this is kept under what it takes. Counted per
// level of the parser, which is two for a pair of parentheses.
//
// A chain is one thing after another -- a + b + c + ..., c ? a : d ? b : ...,
// if ... else if ..., the cases of a switch. The tree is as deep as the
// chain is long, and sema and the emitter recurse through it (on a stack made
// for it: dil_stack.h), but the C++ is written in a row, so a chain may be
// long. How long is again what the C++ compilers take, measured
// (tests/regress/cases-1001/stack_depth.ps1): clang and MSVC both read
// 5000 operators or 5000 ifs in a row; MSVC gives up on a chain of `?:`
// somewhere past 400 (C1026).
constexpr int kNestDefault   = 200;
constexpr int kNestCompiling = 200;
constexpr int kChainLimit    = 5000;
constexpr int kTernaryLimit  = 400;
// Statements inside statements: an `if` in an `if` in a `for`. MSVC counts an
// `if` and its block as two of the 128 nested blocks it takes (C1061).
constexpr int kStmtNest      = 60;

// The check pass over Components nothing names (File::unused_components): with
// it set, parse() makes each of them as if `.create()` were written, so sema
// checks what it holds. dil_main.cpp sets it for that pass alone.
extern bool g_make_unused_components;

// `css_colors`: the file is one of the controls DIL ships; see Expr::css_color.
File parse(const std::vector<Token>& toks, Diags& d, bool css_colors = false,
           int max_nest = kNestDefault);

// Whether `title` is written on an element: what makes a Menu inside a Menu a
// submenu, and one in a MenuBar an entry.
bool has_title(const Element& el);

// A menu with a title, wrapped in the entry that opens it: a MenuBarItem in a
// MenuBar (`bar`), else a MenuItem, a submenu's row. `child` becomes the entry,
// the menu inside it. `id`: the menu's, when it was written without one.
void wrap_titled_menu(ElementPtr& child, bool bar, const std::string& id);

// A string token's raw body with its escapes decoded (the lexer hands them
// through untouched). Shared with the .nav front end, which re-encodes string
// defaults for the overlay it writes (dilc review 2026-10-18).
// `js`: an expression's string literal, read as JavaScript reads
// one -- \b \f \v, a line continued by a backslash, and any other escaped
// character as itself ("50\% off" is "50% off"). Off for the strings that
// name a header, a class or a path, where a backslash stays what it is.
std::string unescape(const std::string& raw, bool js = false);

} // namespace dilc
