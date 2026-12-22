// DIL compiler: the formatter, `dilc --format`.
#pragma once

#include <string>
#include <vector>

namespace dilc {

struct FormatOptions
{
    int indent = 4;   // spaces a level; `.dilformat` can say otherwise
};

// What a file is, by its extension: which lexer settings it is read with.
enum class FormatKind
{
    Dil,
    Req,
    Qry,
    Nav,
};

FormatKind format_kind_of(const std::string& path);

// The file as the formatter writes it. When the source does not lex cleanly,
// or when the result would not lex to the same tokens (which would be a bug
// here), the source comes back unchanged and `error` says why.
std::string format_text(const std::string& src, FormatKind kind, const FormatOptions& opt,
                        std::string* error = nullptr);

// The options for a file: `.dilformat` in its directory or the nearest one
// above it. A line `indent: 2` is all it holds; anything else is ignored.
FormatOptions format_options_for(const std::string& path);

// dilc --format [--write | -i | --check] [file...]: no file reads stdin and
// writes stdout (as a .dil, or as `--kind req|qry|nav` says, or as if it were
// the file `--path <file>` names: its kind, and the .dilformat above it).
int format_main(const std::vector<std::string>& args);

} // namespace dilc
