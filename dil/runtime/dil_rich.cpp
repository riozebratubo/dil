// DIL - RichText: a Text whose markup is worked out while it runs.
//
// Its own translation unit, and the only thing that reaches the parser at run
// time. dilc emits one of these only when `text` is not a literal; a literal is
// parsed at build time and arrives as a plain string with its runs beside it,
// so a screen with only literal markup links neither this nor the parser.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_text_edit.h"

namespace dil {

void RichText::tick(const Ctx& c)
{
    Text::tick(c);
    refresh_markup();
}

void RichText::refresh_markup()
{
    if (text == parsed_from_)
        return;
    parsed_from_ = text;

    std::string              plain;
    std::vector<RichSpan>    runs;
    std::vector<std::string> links;
    rich::parse(text.c_str(), text.c_str() + text.size(), plain, runs, &links);
    set_rich(plain, runs.data(), (int)runs.size());
    for (const std::string& l : links)
        add_link(l);
}

// The same for a TextEdit: `text` is kept as written, and what shows is its
// plain text with the runs over it.
void RichTextEdit::set_text(const std::string& source)
{
    if (source == source_)
        return;
    source_ = source;
    std::string              plain;
    std::vector<RichSpan>    runs;
    std::vector<std::string> links;
    rich::parse(source.c_str(), source.c_str() + source.size(), plain, runs, &links);
    set_rich(plain, runs.data(), (int)runs.size());
    for (const std::string& l : links)
        add_link(l);
}

} // namespace dil
