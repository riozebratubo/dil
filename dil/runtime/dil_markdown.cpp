// DIL - MarkdownText: a Text whose `text` is Markdown worked out while it runs
// (textFormat: Text.MarkdownText with a built string -- an article's body).
//
// Its own translation unit, and with dil_rich_md.cpp the only thing that
// reaches the Markdown converter at run time. dilc emits one only when `text`
// is not a literal; a Markdown literal is converted and parsed at build time.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_text_edit.h"

namespace dil {

void MarkdownText::tick(const Ctx& c)
{
    Text::tick(c);
    refresh_markup();
}

void MarkdownText::refresh_markup()
{
    if (text == parsed_from_)
        return;
    parsed_from_ = text;

    const std::string     markup = rich::markdown_to_markup(text.c_str(), text.c_str() + text.size());
    std::string              plain;
    std::vector<RichSpan>    runs;
    std::vector<std::string> links;
    rich::parse(markup.c_str(), markup.c_str() + markup.size(), plain, runs, &links);
    set_rich(plain, runs.data(), (int)runs.size());
    for (const std::string& l : links)
        add_link(l);
}

// The same for a TextEdit: `text` is kept as written, and what shows is its
// plain text with the runs over it.
void MarkdownTextEdit::set_text(const std::string& source)
{
    if (source == source_)
        return;
    source_ = source;
    const std::string        markup = rich::markdown_to_markup(source.c_str(), source.c_str() + source.size());
    std::string              plain;
    std::vector<RichSpan>    runs;
    std::vector<std::string> links;
    rich::parse(markup.c_str(), markup.c_str() + markup.size(), plain, runs, &links);
    set_rich(plain, runs.data(), (int)runs.size());
    for (const std::string& l : links)
        add_link(l);
}

} // namespace dil
