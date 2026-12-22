// DIL - the document model. See dil_flow.h.
#include "dil/doc/dil_flow.h"

#include <algorithm>

namespace dil {
namespace doc {
namespace flow {

namespace {

// Elements deeper than this give only their text, as browsers flatten them.
constexpr int kDepth = 512;

// --- characters -------------------------------------------------------------

// HTML's white space, which CSS collapses.
bool collapsible(char32_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

// White space of any width, but not a no-break space: none of it is shown at the
// start of a line and, unless kept, a run of it is one space. (CSS collapses
// only HTML's; positions have always been counted this way.)
bool space(char32_t c)
{
    return collapsible(c) || c == 0x0B || c == 0x85 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028
        || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// The parser has made the bytes well-formed UTF-8.
std::u32string decode(const std::string& in)
{
    std::u32string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();)
    {
        const unsigned char lead = (unsigned char)in[i++];
        const int more = lead < 0x80 ? 0 : lead < 0xE0 ? 1 : lead < 0xF0 ? 2 : 3;
        char32_t c = more == 0 ? lead : lead & (0x3F >> more);
        for (int k = 0; k < more && i < in.size(); ++k)
            c = (c << 6) | ((unsigned char)in[i++] & 0x3F);
        out += c;
    }
    return out;
}

int units(const std::u32string& s)
{
    int n = 0;
    for (char32_t c : s)
        n += c > 0xFFFF ? 2 : 1;
    return n;
}

// A whole number at the start of an attribute, as HTML reads one.
bool integer(const std::string* s, int& out)
{
    if (!s)
        return false;
    size_t i = 0;
    while (i < s->size() && collapsible((unsigned char)(*s)[i]))
        ++i;
    bool negative = false;
    if (i < s->size() && ((*s)[i] == '-' || (*s)[i] == '+'))
        negative = (*s)[i++] == '-';
    long long n = 0;
    int digits = 0;
    for (; i < s->size() && (*s)[i] >= '0' && (*s)[i] <= '9'; ++i, ++digits)
        n = std::min(n * 10 + ((*s)[i] - '0'), 1000000000LL);
    if (!digits)
        return false;
    out = (int)(negative ? -n : n);
    return true;
}

// --- the builder ------------------------------------------------------------

struct List
{
    int next = 1;
    int step = 1;
};

// Where the walk is inside one column of blocks: the body, or a cell.
struct Column
{
    std::vector<Item> items;
    int  block = -1;            // the block being filled
    bool closed = false;        // a block element ended: what comes next starts another
    bool held = false;          // an empty block a following block element may not take
    bool spaced = false;        // the text ends in a space that further ones collapse into
};

struct Anchor
{
    std::string name;
    int block, at;              // at: a character of the block's text
};

class Builder
{
public:
    Builder(const html::Dom& dom, const std::vector<css::Style>& styles) : dom_(dom), styles_(styles) {}

    Flow run()
    {
        lists_.push_back({});
        new_block(0);
        node(0);
        flow_.body = std::move(column_.items);
        finish();
        return std::move(flow_);
    }

private:
    const html::Dom& dom_;
    const std::vector<css::Style>& styles_;
    Flow flow_;
    Column column_;
    std::vector<int>  owners_{ 0 };     // the open block elements, innermost last
    std::vector<int>  links_{ -1 };
    std::vector<List> lists_;
    std::vector<std::string> pending_;  // anchors waiting for something to stand before
    std::vector<Anchor> anchors_;
    bool has_title_ = false;
    int  depth_ = 0;

    Block& current() { return flow_.blocks[(size_t)column_.block]; }
    bool empty() { return current().text.empty() && !current().rule; }

    void new_block(int owner)
    {
        Block b;
        b.node = owner;
        column_.block = (int)flow_.blocks.size();
        column_.items.push_back({ column_.block, -1 });
        flow_.blocks.push_back(std::move(b));
        column_.closed = column_.held = column_.spaced = false;
    }

    // A block element begins. An empty block is taken over rather than left.
    void open_block(int owner)
    {
        if (!empty() || column_.held)
            new_block(owner);
        else
        {
            current().node = owner;
            column_.closed = false;
        }
    }

    // Something is about to be put in the flow.
    void ready()
    {
        if (!column_.closed)
            return;
        if (empty())
        {
            current().node = owners_.back();
            column_.closed = column_.held = false;
        }
        else
            new_block(owners_.back());
    }

    void resolve_anchors()
    {
        for (std::string& name : pending_)
            anchors_.push_back({ std::move(name), column_.block, (int)current().text.size() });
        pending_.clear();
    }

    void put(char32_t c, int style, bool spaced = false)
    {
        ready();
        resolve_anchors();
        Block& b = current();
        const int link = links_.back();
        if (b.runs.empty() || b.runs.back().node != style || b.runs.back().link != link)
            b.runs.push_back({ (int)b.text.size(), style, link });
        b.text += c;
        column_.spaced = spaced;
    }

    bool at_line_start() { return column_.closed || current().text.empty() || current().text.back() == kLineBreak; }

    // A newline that is kept ends its block, whether or not anything was in it.
    void hard_break()
    {
        ready();
        resolve_anchors();
        new_block(owners_.back());
    }

    // Is this the last thing inside a <pre>?
    bool ends_pre(int i)
    {
        for (; i >= 0; i = dom_[i].parent)
        {
            if (dom_[i].kind == html::Kind::Element && dom_[i].name == "pre")
                return true;
            if (dom_[i].next >= 0)
                return false;
        }
        return false;
    }

    // `before` is the element ahead of it among its siblings, or -1.
    void text(int i, int before)
    {
        const int parent = dom_[i].parent;
        const css::WhiteSpace ws = styles_[(size_t)parent].white_space;
        const bool keep_lines = ws == css::WhiteSpace::Pre || ws == css::WhiteSpace::PreWrap;
        const std::u32string s = decode(dom_[i].data);

        if (keep_lines)
        {
            size_t n = s.size();
            if (n && s[n - 1] == '\n' && ends_pre(i))
                --n;
            for (size_t k = 0; k < n; ++k)
                if (s[k] == '\n')
                    hard_break();
                else
                    put(s[k], parent);
            return;
        }

        // Blank text between blocks. One character after a block element is only
        // the markup's layout; more of it is a space at the end of the block before.
        if (column_.closed
            && std::all_of(s.begin(), s.end(), [](char32_t c) { return space(c) || c == 0xA0; }))
        {
            if (s.size() == 1 && before >= 0 && styles_[(size_t)before].display != css::Display::Inline)
                return;
            if (std::all_of(s.begin(), s.end(), collapsible))
            {
                if (!current().text.empty() && current().text.back() != kLineBreak && !column_.spaced)
                {
                    column_.closed = false;
                    put(' ', parent, true);
                    column_.closed = true;
                }
                return;
            }
        }

        const bool pre_line = ws == css::WhiteSpace::PreLine;
        for (char32_t c : s)
        {
            if (pre_line && c == '\n')
            {
                if (!at_line_start() && column_.spaced)
                    current().text.pop_back();
                hard_break();
            }
            else if (!space(c))
                put(c, parent);
            else if (!at_line_start() && !column_.spaced)
                put(collapsible(c) ? (char32_t)' ' : c, parent, true);
        }
    }

    void children(int i)
    {
        int before = -1;
        for (int c = dom_[i].first_child; c >= 0; c = dom_[c].next)
        {
            if (depth_ < kDepth)
                node(c, before);
            else
                flatten(c);
            if (dom_[c].kind == html::Kind::Element)
                before = c;
        }
    }

    // The text under a node, without walking into it by recursion.
    void flatten(int root)
    {
        for (int i = root; i >= 0;)
        {
            const html::Node& n = dom_[i];
            if (n.kind == html::Kind::Text)
                text(i, -1);
            if (n.first_child >= 0 && n.kind == html::Kind::Element
                && styles_[(size_t)i].display != css::Display::None)
            {
                i = n.first_child;
                continue;
            }
            while (i != root && dom_[i].next < 0)
                i = dom_[i].parent;
            i = i == root ? -1 : dom_[i].next;
        }
    }

    void node(int i, int before = -1)
    {
        const html::Node& n = dom_[i];
        if (n.kind == html::Kind::Text)
        {
            if (n.parent > 0)
                text(i, before);
            return;
        }
        if (n.kind == html::Kind::Document)
        {
            children(i);
            return;
        }
        if (n.kind != html::Kind::Element)
            return;

        const bool is_html = n.ns == html::Ns::Html;
        if (is_html && n.name == "title" && !has_title_)
            title(i);
        const css::Style& style = styles_[(size_t)i];
        if (style.display == css::Display::None)
        {
            // <head> shows nothing, but the document's title is in it.
            if (is_html && n.name == "head" && !has_title_)
                for (int c = n.first_child; c >= 0; c = dom_[c].next)
                    if (dom_[c].kind == html::Kind::Element && dom_[c].ns == html::Ns::Html && dom_[c].name == "title")
                    {
                        title(c);
                        break;
                    }
            return;
        }

        if (const std::string* id = n.attr("id"))
            pending_.push_back(*id);
        if (is_html && n.name == "a")
            if (const std::string* name = n.attr("name"))
                pending_.push_back(*name);

        if (is_html && n.name == "br")
        {
            put(kLineBreak, i);
            return;
        }
        if (is_html && n.name == "img")
        {
            const bool block = style.display != css::Display::Inline;
            if (block)
                open_block(i);
            put(kPicture, i);
            current().pictures.push_back(i);
            if (block)
                column_.closed = true;
            return;
        }
        if (is_html && n.name == "hr")
        {
            open_block(i);
            resolve_anchors();
            current().rule = true;
            column_.closed = true;
            return;
        }
        ++depth_;
        element(i, style);
        --depth_;
    }

    void element(int i, const css::Style& style)
    {
        const html::Node& n = dom_[i];
        const bool is_html = n.ns == html::Ns::Html;
        if (is_html && n.name == "table" && style.display == css::Display::Table)
        {
            table(i);
            return;
        }

        const bool link = is_html && n.name == "a" && n.attr("href");
        if (link)
            links_.push_back(i);
        const bool list = is_html && (n.name == "ol" || n.name == "ul" || n.name == "menu");
        if (list)
            lists_.push_back(list_of(i));

        if (style.display == css::Display::Inline)
            children(i);
        else
        {
            open_block(i);
            owners_.push_back(i);
            if (style.display == css::Display::ListItem)
                list_item(i);
            else
                children(i);
            owners_.pop_back();
            column_.closed = true;
        }

        if (list)
            lists_.pop_back();
        if (link)
            links_.pop_back();
    }

    List list_of(int i)
    {
        const html::Node& n = dom_[i];
        List l;
        if (n.name != "ol")
            return l;
        const bool reversed = n.attr("reversed") != nullptr;
        l.step = reversed ? -1 : 1;
        if (!integer(n.attr("start"), l.next) && reversed)
        {
            l.next = 0;
            for (int c = n.first_child; c >= 0; c = dom_[c].next)
                if (dom_[c].kind == html::Kind::Element && styles_[(size_t)c].display == css::Display::ListItem)
                    ++l.next;
        }
        return l;
    }

    void list_item(int i)
    {
        List& list = lists_.back();
        int number = list.next;
        integer(dom_[i].attr("value"), number);
        list.next = number + list.step;

        const css::ListType type = styles_[(size_t)i].list_type;
        current().marked = type != css::ListType::None;
        current().marker = type;
        current().number = number;
        const int block = column_.block;
        children(i);
        // An item with nothing in it leaves no marker for what takes its block.
        if (column_.block == block && empty())
            current().marked = false;
    }

    void title(int i)
    {
        has_title_ = true;
        std::string out;
        bool space = false;
        for (int c = dom_[i].first_child; c >= 0; c = dom_[c].next)
            if (dom_[c].kind == html::Kind::Text)
                for (char ch : dom_[c].data)
                {
                    if (collapsible((unsigned char)ch))
                        space = !out.empty();
                    else
                    {
                        if (space)
                            out += ' ';
                        out += ch;
                        space = false;
                    }
                }
        flow_.title = std::move(out);
    }

    // --- tables -------------------------------------------------------------

    struct Parts
    {
        std::vector<int> captions;
        std::vector<std::vector<int>> rows;     // the cells of each, as written
    };

    void parts(int i, Parts& out)
    {
        for (int c = dom_[i].first_child; c >= 0; c = dom_[c].next)
        {
            if (dom_[c].kind != html::Kind::Element)
                continue;
            const css::Display d = styles_[(size_t)c].display;
            if (d == css::Display::None)
                continue;
            if (d == css::Display::Caption)
                out.captions.push_back(c);
            else if (d == css::Display::RowGroup)
                parts(c, out);
            else if (d == css::Display::Row)
            {
                out.rows.emplace_back();
                for (int cell = dom_[c].first_child; cell >= 0; cell = dom_[cell].next)
                    if (dom_[cell].kind == html::Kind::Element && styles_[(size_t)cell].display == css::Display::Cell)
                        out.rows.back().push_back(cell);
            }
        }
    }

    // colspan and rowspan, within HTML's limits.
    int span(int cell, const char* name, int most)
    {
        int n = 1;
        if (!integer(dom_[cell].attr(name), n) || n < 0)
            return 1;
        return n == 0 ? (most == 1000 ? 1 : most) : std::min(n, most);
    }

    // Which slots each cell takes: the first free ones of its row.
    Table grid(int node, const Parts& p)
    {
        Table t;
        t.node = node;
        t.rows = (int)p.rows.size();
        std::vector<std::vector<bool>> taken((size_t)t.rows);
        const auto take = [&](int row, int column) {
            std::vector<bool>& r = taken[(size_t)row];
            if ((int)r.size() <= column)
                r.resize((size_t)column + 1);
            r[(size_t)column] = true;
        };
        const auto is_taken = [&](int row, int column) {
            const std::vector<bool>& r = taken[(size_t)row];
            return column < (int)r.size() && r[(size_t)column];
        };
        // A hostile table cannot ask for more slots than this.
        long long budget = 100000;
        for (int row = 0; row < t.rows; ++row)
        {
            int column = 0;
            for (int cell : p.rows[(size_t)row])
            {
                while (is_taken(row, column))
                    ++column;
                Cell c;
                c.node = cell;
                c.row = row;
                c.column = column;
                c.columns = span(cell, "colspan", 1000);
                c.rows = std::min(span(cell, "rowspan", 65534), t.rows - row);
                if ((long long)c.columns * c.rows > budget)
                    c.columns = c.rows = 1;
                budget -= (long long)c.columns * c.rows;
                for (int y = 0; y < c.rows; ++y)
                    for (int x = 0; x < c.columns; ++x)
                        take(row + y, column + x);
                t.columns = std::max(t.columns, column + c.columns);
                column += c.columns;
                t.cells.push_back(std::move(c));
            }
        }
        // Short rows are made up, each after its own cells.
        std::vector<Cell> all;
        size_t next = 0;
        for (int row = 0; row < t.rows; ++row)
        {
            while (next < t.cells.size() && t.cells[next].row == row)
                all.push_back(std::move(t.cells[next++]));
            for (int column = 0; budget > 0 && column < t.columns; ++column)
                if (!is_taken(row, column))
                {
                    Cell c;
                    c.row = row;
                    c.column = column;
                    all.push_back(std::move(c));
                    --budget;
                }
        }
        t.cells = std::move(all);
        return t;
    }

    void table(int i)
    {
        Parts p;
        parts(i, p);
        const int owner = owners_.back();
        for (int caption : p.captions)
        {
            open_block(caption);
            owners_.push_back(caption);
            children(caption);
            owners_.pop_back();
            column_.closed = true;
        }
        if (std::all_of(p.rows.begin(), p.rows.end(), [](const std::vector<int>& r) { return r.empty(); }))
            return;

        Table t = grid(i, p);
        // The block before the table is the one being filled, empty or not.
        const int index = (int)flow_.tables.size();
        flow_.tables.emplace_back();
        column_.items.push_back({ -1, index });

        Column outer = std::move(column_);
        bool last_empty = false;
        for (Cell& c : t.cells)
        {
            const int node = c.node >= 0 ? c.node : i;
            column_ = Column();
            new_block(node);
            if (c.node >= 0)
            {
                if (const std::string* id = dom_[c.node].attr("id"))
                    pending_.push_back(*id);
                owners_.push_back(c.node);
                children(c.node);
                owners_.pop_back();
            }
            last_empty = empty();
            c.items = std::move(column_.items);
        }
        column_ = std::move(outer);
        flow_.tables[(size_t)index] = std::move(t);

        // The block after it takes text that follows. A block element starts its
        // own instead, unless the last cell was empty.
        new_block(owner);
        column_.held = !last_empty;
    }

    void finish()
    {
        int pos = 0;
        for (Block& b : flow_.blocks)
        {
            b.pos = pos;
            b.len = units(b.text) + 1;
            pos += b.len;
        }
        flow_.length = pos;
        for (const Anchor& a : anchors_)
        {
            const Block& b = flow_.blocks[(size_t)a.block];
            flow_.anchors.emplace(a.name, b.pos + units(b.text.substr(0, (size_t)a.at)));
        }
    }
};

} // namespace

Flow build(const html::Dom& dom, const std::vector<css::Style>& styles)
{
    if (dom.nodes.empty())
        return {};
    return Builder(dom, styles).run();
}

} // namespace flow
} // namespace doc
} // namespace dil
