// DILdbg's text side: reading a source, colouring it
// with a small DIL tokenizer, and listing a project's files.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dildbg {

// One run of colour in a line: code points from the line's start.
struct Span
{
    int      start  = 0;
    int      length = 0;
    uint32_t color  = 0;   // 0xAABBGGRR, dil::Color's packing
};

struct Line
{
    std::string       text;   // tabs expanded to 4 columns, no line ending
    std::vector<Span> spans;
};

// The colours the tokenizer uses: one set for a dark theme, one for a light one.
struct Palette
{
    uint32_t keyword, type, element, property, handler, string, number, comment, native_code;
    static Palette dark();
    static Palette light();
};

// Splits `text` into lines and colours them. `language` is the file's
// extension without the dot ("dil", "req", "qry", "cpp", "h", ...); anything
// but dil, req and qry is coloured as C++, which is close enough for the
// generated code and the runtime a frame may land in.
std::vector<Line> colour(const std::string& text, const std::string& language, const Palette& p);

bool read_file(const std::string& path, std::string& out);

// A project's tree: the files DILdbg shows, folders first, build output and
// version control left out.
struct FileEntry
{
    std::string            name;
    std::string            path;   // with forward slashes
    bool                   is_dir = false;
    std::vector<FileEntry> children;
};
FileEntry list_project(const std::string& dir);

// Forward slashes, no trailing slash, the drive letter in upper case: how
// paths are compared and kept.
std::string norm_path(const std::string& path);
std::string file_name(const std::string& path);
std::string extension(const std::string& path);   // lower case, without the dot
std::string parent_dir(const std::string& path);
bool        exists(const std::string& path);
bool        is_dir(const std::string& path);

} // namespace dildbg
