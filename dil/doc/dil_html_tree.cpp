// DIL - HTML tree construction: HTML standard 13.2.6, scripting disabled.
#include "dil/doc/dil_html_token.h"

#include <string.h>

#include <algorithm>

namespace dil {
namespace doc {
namespace html {

namespace {

enum class Mode : uint8_t
{
    Initial, BeforeHtml, BeforeHead, InHead, InHeadNoscript, AfterHead, InBody, Text, InTable,
    InTableText, InCaption, InColumnGroup, InTableBody, InRow, InCell, InTemplate, AfterBody,
    InFrameset, AfterFrameset, AfterAfterBody, AfterAfterFrameset,
};

enum class Scope : uint8_t { Default, ListItem, Button, Table };

// Whether `name` is one of the space-separated names of `list`.
bool in(std::string_view name, const char* list)
{
    for (const char* p = list; *p;)
    {
        const char* e = p;
        while (*e && *e != ' ')
            ++e;
        if (name == std::string_view(p, (size_t)(e - p)))
            return true;
        p = *e ? e + 1 : e;
    }
    return false;
}

const char* const kHeadings = "h1 h2 h3 h4 h5 h6";
const char* const kVoid = "area base basefont bgsound br col embed frame hr img input keygen link meta "
                          "param source track wbr";
const char* const kSpecial =
    "address applet area article aside base basefont bgsound blockquote body br button caption center "
    "col colgroup dd details dir div dl dt embed fieldset figcaption figure footer form frame frameset "
    "h1 h2 h3 h4 h5 h6 head header hgroup hr html iframe img input keygen li link listing main marquee "
    "menu meta nav noembed noframes noscript object ol p param plaintext pre script search section "
    "select source style summary table tbody td template textarea tfoot th thead title tr track ul wbr xmp";

std::string lowered(std::string_view s)
{
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
    return out;
}

bool starts_with(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// The public identifiers that put a document in quirks mode.
bool quirks_public(const std::string& id, bool has_system)
{
    static const char* const kPrefixes[] = {
        "+//silmaril//dtd html pro v0r11 19970101//", "-//as//dtd html 3.0 aswedit + extensions//",
        "-//advasoft ltd//dtd html 3.0 aswedit + extensions//", "-//ietf//dtd html 2.0 level 1//",
        "-//ietf//dtd html 2.0 level 2//", "-//ietf//dtd html 2.0 strict level 1//",
        "-//ietf//dtd html 2.0 strict level 2//", "-//ietf//dtd html 2.0 strict//", "-//ietf//dtd html 2.0//",
        "-//ietf//dtd html 2.1e//", "-//ietf//dtd html 3.0//", "-//ietf//dtd html 3.2 final//",
        "-//ietf//dtd html 3.2//", "-//ietf//dtd html 3//", "-//ietf//dtd html level 0//",
        "-//ietf//dtd html level 1//", "-//ietf//dtd html level 2//", "-//ietf//dtd html level 3//",
        "-//ietf//dtd html strict level 0//", "-//ietf//dtd html strict level 1//",
        "-//ietf//dtd html strict level 2//", "-//ietf//dtd html strict level 3//",
        "-//ietf//dtd html strict//", "-//ietf//dtd html//", "-//metrius//dtd metrius presentational//",
        "-//microsoft//dtd internet explorer 2.0 html strict//", "-//microsoft//dtd internet explorer 2.0 html//",
        "-//microsoft//dtd internet explorer 2.0 tables//", "-//microsoft//dtd internet explorer 3.0 html strict//",
        "-//microsoft//dtd internet explorer 3.0 html//", "-//microsoft//dtd internet explorer 3.0 tables//",
        "-//netscape comm. corp.//dtd html//", "-//netscape comm. corp.//dtd strict html//",
        "-//o'reilly and associates//dtd html 2.0//", "-//o'reilly and associates//dtd html extended 1.0//",
        "-//o'reilly and associates//dtd html extended relaxed 1.0//", "-//sq//dtd html 2.0 hotmetal + extensions//",
        "-//softquad software//dtd hotmetal pro 6.0::19990601::extensions to html 4.0//",
        "-//softquad//dtd hotmetal pro 4.0::19971010::extensions to html 4.0//",
        "-//spyglass//dtd html 2.0 extended//", "-//sun microsystems corp.//dtd hotjava html//",
        "-//sun microsystems corp.//dtd hotjava strict html//", "-//w3c//dtd html 3 1995-03-24//",
        "-//w3c//dtd html 3.2 draft//", "-//w3c//dtd html 3.2 final//", "-//w3c//dtd html 3.2//",
        "-//w3c//dtd html 3.2s draft//", "-//w3c//dtd html 4.0 frameset//", "-//w3c//dtd html 4.0 transitional//",
        "-//w3c//dtd html experimental 19960712//", "-//w3c//dtd html experimental 970421//",
        "-//w3c//dtd w3 html//", "-//w3o//dtd w3 html 3.0//", "-//webtechs//dtd mozilla html 2.0//",
        "-//webtechs//dtd mozilla html//",
    };
    if (id == "-//w3o//dtd w3 html strict 3.0//en//" || id == "-/w3c/dtd html 4.0 transitional/en" || id == "html")
        return true;
    for (const char* p : kPrefixes)
        if (starts_with(id, p))
            return true;
    return !has_system && (starts_with(id, "-//w3c//dtd html 4.01 frameset//") ||
                           starts_with(id, "-//w3c//dtd html 4.01 transitional//"));
}

// Foreign content's case adjustments: the tokenizer lower-cased the names.
void adjust_case(Ns ns, std::string& name, std::vector<Attr>& attrs)
{
    if (ns == Ns::Svg)
    {
        static const char* const kElements =
            "altGlyph altGlyphDef altGlyphItem animateColor animateMotion animateTransform clipPath "
            "feBlend feColorMatrix feComponentTransfer feComposite feConvolveMatrix feDiffuseLighting "
            "feDisplacementMap feDistantLight feDropShadow feFlood feFuncA feFuncB feFuncG feFuncR "
            "feGaussianBlur feImage feMerge feMergeNode feMorphology feOffset fePointLight "
            "feSpecularLighting feSpotLight feTile feTurbulence foreignObject glyphRef linearGradient "
            "radialGradient textPath";
        static const char* const kAttributes =
            "attributeName attributeType baseFrequency baseProfile calcMode clipPathUnits diffuseConstant "
            "edgeMode filterUnits glyphRef gradientTransform gradientUnits kernelMatrix kernelUnitLength "
            "keyPoints keySplines keyTimes lengthAdjust limitingConeAngle markerHeight markerUnits "
            "markerWidth maskContentUnits maskUnits numOctaves pathLength patternContentUnits "
            "patternTransform patternUnits pointsAtX pointsAtY pointsAtZ preserveAlpha "
            "preserveAspectRatio primitiveUnits refX refY repeatCount repeatDur requiredExtensions "
            "requiredFeatures specularConstant specularExponent spreadMethod startOffset stdDeviation "
            "stitchTiles surfaceScale systemLanguage tableValues targetX targetY textLength viewBox "
            "viewTarget xChannelSelector yChannelSelector zoomAndPan";
        auto recase = [](std::string& s, const char* list) {
            for (const char* p = list; *p;)
            {
                const char* e = strchr(p, ' ');
                const size_t len = e ? (size_t)(e - p) : strlen(p);
                if (s.size() == len && lowered(std::string_view(p, len)) == s)
                {
                    s.assign(p, len);
                    return;
                }
                p += len + (e ? 1 : 0);
            }
        };
        recase(name, kElements);
        for (Attr& a : attrs)
            recase(a.name, kAttributes);
    }
    else if (ns == Ns::MathMl)
        for (Attr& a : attrs)
            if (a.name == "definitionurl")
                a.name = "definitionURL";
}

class Builder
{
public:
    Builder(Dom& dom, std::string_view input) : dom_(dom), tok_(input)
    {
        dom_.nodes.emplace_back();
        dom_.nodes[0].kind = Kind::Document;
        const size_t at = input.find_first_not_of(" \t\n\f");
        dom_.xhtml = at != std::string_view::npos && input.substr(at, 5) == "<?xml";
    }

    void context(Ns ns, std::string_view name);
    void run();

private:
    Node& node(int i) { return dom_.nodes[(size_t)i]; }
    int   current() const { return open_.back(); }
    bool  is(int i, const char* names)
    {
        const Node& n = node(i);
        return n.ns == Ns::Html && n.kind == Kind::Element && in(n.name, names);
    }
    bool current_is(const char* names) { return !open_.empty() && is(current(), names); }
    int  in_stack(const char* names)
    {
        for (size_t i = open_.size(); i-- > 0;)
            if (is(open_[i], names))
                return open_[i];
        return -1;
    }

    // ---- the tree -----------------------------------------------------------
    int  new_node(Kind kind)
    {
        dom_.nodes.emplace_back();
        dom_.nodes.back().kind = kind;
        return (int)dom_.nodes.size() - 1;
    }
    void detach(int child);
    void insert(int parent, int before, int child);
    void place(int target, int& parent, int& before);
    void insert_text(const std::string& text);
    void add_text(int parent, int before, const std::string& text);
    void add_comment(const Token& t, int parent = -1);
    int  create(const std::string& name, const std::vector<Attr>& attrs, Ns ns);
    int  insert_element(const std::string& name, const std::vector<Attr>& attrs, Ns ns = Ns::Html);
    int  insert_element(const Token& t) { return insert_element(t.name, t.attrs); }
    int  insert_named(const char* name) { return insert_element(name, {}); }
    void pop() { open_.pop_back(); }
    void pop_until(const char* names)
    {
        while (!open_.empty())
        {
            const bool found = is(current(), names);
            pop();
            if (found)
                return;
        }
    }
    void pop_until_node(int n)
    {
        while (!open_.empty())
        {
            const int top = current();
            pop();
            if (top == n)
                return;
        }
    }
    void remove_open(int n) { open_.erase(std::remove(open_.begin(), open_.end(), n), open_.end()); }

    // ---- the stack's scopes -------------------------------------------------
    bool scope_boundary(int i, Scope scope);
    bool has_in_scope(const char* names, Scope scope = Scope::Default);
    bool node_in_scope(int target);
    void implied(const char* except = "")
    {
        while (!open_.empty() && is(current(), "dd dt li optgroup option p rb rp rt rtc") && !is(current(), except))
            pop();
    }
    void close_p()
    {
        if (!has_in_scope("p", Scope::Button))
            return;
        implied("p");
        pop_until("p");
    }

    // ---- active formatting elements (-1 is a marker) ------------------------
    void push_formatting(int n);
    void reconstruct();
    void clear_to_marker()
    {
        while (!formatting_.empty())
        {
            const int e = formatting_.back();
            formatting_.pop_back();
            if (e < 0)
                return;
        }
    }
    int formatting_named(const std::string& name)
    {
        for (size_t i = formatting_.size(); i-- > 0 && formatting_[i] >= 0;)
            if (node(formatting_[i]).name == name)
                return formatting_[i];
        return -1;
    }
    void adoption(Token& t);
    void any_other_end_tag(Token& t);

    // ---- modes --------------------------------------------------------------
    bool dispatch(Token& t);
    bool run_mode(Mode m, Token& t);
    bool foreign(Token& t);
    bool initial(Token& t);
    bool before_html(Token& t);
    bool before_head(Token& t);
    bool in_head(Token& t);
    bool in_head_noscript(Token& t);
    bool after_head(Token& t);
    bool in_body(Token& t);
    bool in_body_start(Token& t);
    bool in_body_end(Token& t);
    bool text_mode(Token& t);
    bool in_table(Token& t);
    bool in_table_anything(Token& t);
    bool in_table_text(Token& t);
    bool in_caption(Token& t);
    bool in_column_group(Token& t);
    bool in_table_body(Token& t);
    bool in_row(Token& t);
    bool in_cell(Token& t);
    bool in_template(Token& t);
    bool after_body(Token& t);
    bool in_frameset(Token& t);
    bool after_frameset(Token& t);
    bool after_after(Token& t);
    void reset_mode();
    void raw_element(Token& t, Content c)
    {
        insert_element(t);
        tok_.set_content(c, t.name);
        original_ = mode_;
        mode_ = Mode::Text;
    }
    void clear_to(const char* names)
    {
        while (!open_.empty() && !is(current(), names))
            pop();
    }
    int adjusted_current()
    {
        return fragment_context_ >= 0 && open_.size() == 1 ? fragment_context_ : current();
    }
    bool mathml_text_point(int n)
    {
        return node(n).ns == Ns::MathMl && in(node(n).name, "mi mo mn ms mtext");
    }
    bool html_point(int n)
    {
        const Node& e = node(n);
        if (e.ns == Ns::Svg)
            return in(e.name, "foreignObject desc title");
        if (e.ns != Ns::MathMl || e.name != "annotation-xml")
            return false;
        const std::string* enc = e.attr("encoding");
        if (!enc)
            return false;
        const std::string v = lowered(*enc);
        return v == "text/html" || v == "application/xhtml+xml";
    }

    Dom&             dom_;
    Tokenizer        tok_;
    std::vector<int> open_;
    std::vector<int> formatting_;
    std::vector<Mode> template_modes_;
    std::string      table_text_;
    bool             table_text_solid_ = false;   // not all white space
    Mode             mode_ = Mode::Initial;
    Mode             original_ = Mode::Initial;
    int              head_ = -1;
    int              form_ = -1;
    int              fragment_context_ = -1;
    bool             frameset_ok_ = true;
    bool             foster_ = false;
    bool             skip_lf_ = false;
    bool             stopped_ = false;
};

void Builder::detach(int child)
{
    Node& n = node(child);
    if (n.parent < 0)
        return;
    Node& p = node(n.parent);
    (n.prev >= 0 ? node(n.prev).next : p.first_child) = n.next;
    (n.next >= 0 ? node(n.next).prev : p.last_child) = n.prev;
    n.parent = n.prev = n.next = -1;
}

void Builder::insert(int parent, int before, int child)
{
    detach(child);
    Node& n = node(child);
    Node& p = node(parent);
    n.parent = parent;
    n.next = before;
    n.prev = before >= 0 ? node(before).prev : p.last_child;
    (n.prev >= 0 ? node(n.prev).next : p.first_child) = child;
    (before >= 0 ? node(before).prev : p.last_child) = child;
}

// The standard's "appropriate place for inserting a node".
void Builder::place(int target, int& parent, int& before)
{
    parent = target;
    before = -1;
    if (foster_ && is(target, "table tbody tfoot thead tr"))
    {
        size_t i = open_.size();
        while (i-- > 0 && !is(open_[i], "template table"))
        {
        }
        if (i >= open_.size())
            parent = open_.front();
        else if (is(open_[i], "template"))
            parent = open_[i];
        else if (node(open_[i]).parent >= 0)
        {
            before = open_[i];
            parent = node(open_[i]).parent;
            return;
        }
        else
            parent = open_[i - 1];
    }
    if (is(parent, "template") && node(parent).first_child >= 0)
        parent = node(parent).first_child;
}

void Builder::add_text(int parent, int before, const std::string& text)
{
    const int prev = before >= 0 ? node(before).prev : node(parent).last_child;
    if (prev >= 0 && node(prev).kind == Kind::Text)
    {
        node(prev).data += text;
        return;
    }
    const int n = new_node(Kind::Text);
    node(n).data = text;
    insert(parent, before, n);
}

void Builder::insert_text(const std::string& text)
{
    int parent, before;
    place(current(), parent, before);
    if (node(parent).kind != Kind::Document && !text.empty())
        add_text(parent, before, text);
}

void Builder::add_comment(const Token& t, int parent)
{
    int before = -1;
    if (parent < 0)
        place(current(), parent, before);
    const int n = new_node(Kind::Comment);
    node(n).data = t.data;
    insert(parent, before, n);
}

int Builder::create(const std::string& name, const std::vector<Attr>& attrs, Ns ns)
{
    const int n = new_node(Kind::Element);
    node(n).ns = ns;
    node(n).name = name;
    node(n).attrs = attrs;
    if (ns == Ns::Html && name == "template")
    {
        const int content = new_node(Kind::Fragment);
        insert(n, -1, content);
    }
    return n;
}

int Builder::insert_element(const std::string& name, const std::vector<Attr>& attrs, Ns ns)
{
    // Copies: the arguments may live in a node, and create() grows the arena.
    const std::string       own_name = name;
    const std::vector<Attr> own_attrs = attrs;
    const int n = create(own_name, own_attrs, ns);
    int parent, before;
    place(current(), parent, before);
    insert(parent, before, n);
    open_.push_back(n);
    return n;
}

bool Builder::scope_boundary(int i, Scope scope)
{
    const Node& n = node(i);
    if (scope == Scope::Table)
        return is(i, "html table template");
    if (n.ns == Ns::MathMl)
        return in(n.name, "mi mo mn ms mtext annotation-xml");
    if (n.ns == Ns::Svg)
        return in(n.name, "foreignObject desc title");
    if (scope == Scope::ListItem && in(n.name, "ol ul"))
        return true;
    if (scope == Scope::Button && n.name == "button")
        return true;
    return in(n.name, "applet caption html table td th marquee object select template");
}

bool Builder::has_in_scope(const char* names, Scope scope)
{
    for (size_t i = open_.size(); i-- > 0;)
    {
        if (is(open_[i], names))
            return true;
        if (scope_boundary(open_[i], scope))
            return false;
    }
    return false;
}

bool Builder::node_in_scope(int target)
{
    for (size_t i = open_.size(); i-- > 0;)
    {
        if (open_[i] == target)
            return true;
        if (scope_boundary(open_[i], Scope::Default))
            return false;
    }
    return false;
}

void Builder::push_formatting(int n)
{
    // No more than three alike since the last marker.
    int    same = 0;
    size_t earliest = 0;
    for (size_t i = formatting_.size(); i-- > 0 && formatting_[i] >= 0;)
    {
        const Node& a = node(formatting_[i]);
        const Node& b = node(n);
        if (a.name != b.name || a.ns != b.ns || a.attrs.size() != b.attrs.size())
            continue;
        bool equal = true;
        for (const Attr& attr : a.attrs)
        {
            const std::string* v = b.attr(attr.name);
            equal = equal && v && *v == attr.value;
        }
        if (equal)
        {
            ++same;
            earliest = i;
        }
    }
    if (same >= 3)
        formatting_.erase(formatting_.begin() + (ptrdiff_t)earliest);
    formatting_.push_back(n);
}

void Builder::reconstruct()
{
    auto open = [this](int n) { return n < 0 || std::find(open_.begin(), open_.end(), n) != open_.end(); };
    if (formatting_.empty() || open(formatting_.back()))
        return;
    size_t i = formatting_.size() - 1;
    while (i > 0 && !open(formatting_[i - 1]))
        --i;
    for (; i < formatting_.size(); ++i)
        formatting_[i] = insert_element(node(formatting_[i]).name, node(formatting_[i]).attrs);
}

// The standard's "adoption agency algorithm", for misnested formatting tags.
void Builder::adoption(Token& t)
{
    auto index_of = [](const std::vector<int>& v, int n) {
        const auto it = std::find(v.begin(), v.end(), n);
        return it == v.end() ? -1 : (int)(it - v.begin());
    };
    if (current_is(t.name.c_str()) && index_of(formatting_, current()) < 0)
    {
        pop();
        return;
    }
    for (int outer = 0; outer < 8; ++outer)
    {
        const int element = formatting_named(t.name);
        if (element < 0)
        {
            any_other_end_tag(t);
            return;
        }
        const int at = index_of(open_, element);
        if (at < 0)
        {
            formatting_.erase(formatting_.begin() + index_of(formatting_, element));
            return;
        }
        if (!node_in_scope(element))
            return;
        int block = -1;
        for (size_t i = (size_t)at + 1; i < open_.size() && block < 0; ++i)
        {
            const Node& n = node(open_[i]);
            const bool special = n.ns == Ns::Html ? in(n.name, kSpecial)
                                 : mathml_text_point(open_[i]) || n.name == "annotation-xml" ||
                                       (n.ns == Ns::Svg && in(n.name, "foreignObject desc title"));
            if (special)
                block = open_[i];
        }
        if (block < 0)
        {
            pop_until_node(element);
            formatting_.erase(formatting_.begin() + index_of(formatting_, element));
            return;
        }
        const int ancestor = open_[(size_t)at - 1];
        int       bookmark = index_of(formatting_, element);
        int       last = block;
        int       walk = index_of(open_, block);
        for (int inner = 1;; ++inner)
        {
            const int n = open_[(size_t)--walk];
            if (n == element)
                break;
            int in_list = index_of(formatting_, n);
            if (inner > 3 && in_list >= 0)
            {
                formatting_.erase(formatting_.begin() + in_list);
                if (in_list < bookmark)
                    --bookmark;
                in_list = -1;
            }
            if (in_list < 0)
            {
                open_.erase(open_.begin() + walk);
                continue;
            }
            const int clone = create(std::string(node(n).name), std::vector<Attr>(node(n).attrs), Ns::Html);
            formatting_[(size_t)in_list] = clone;
            open_[(size_t)walk] = clone;
            if (last == block)
                bookmark = in_list + 1;
            insert(clone, -1, last);
            last = clone;
        }
        int parent, before;
        const bool was = foster_;
        foster_ = is(ancestor, "table tbody tfoot thead tr");
        place(ancestor, parent, before);
        foster_ = was;
        insert(parent, before, last);

        const int clone = create(std::string(node(element).name), std::vector<Attr>(node(element).attrs), Ns::Html);
        while (node(block).first_child >= 0)
            insert(clone, -1, node(block).first_child);
        insert(block, -1, clone);

        const int old = index_of(formatting_, element);
        formatting_.erase(formatting_.begin() + old);
        if (old < bookmark)
            --bookmark;
        formatting_.insert(formatting_.begin() + std::min(bookmark, (int)formatting_.size()), clone);
        remove_open(element);
        open_.insert(open_.begin() + index_of(open_, block) + 1, clone);
    }
}

void Builder::any_other_end_tag(Token& t)
{
    for (size_t i = open_.size(); i-- > 0;)
    {
        const int   n = open_[i];
        const Node& e = node(n);
        if (e.ns == Ns::Html && e.name == t.name)
        {
            implied(t.name.c_str());
            pop_until_node(n);
            return;
        }
        if (e.ns == Ns::Html ? in(e.name, kSpecial)
                             : mathml_text_point(n) || html_point(n) || e.name == "annotation-xml")
            return;
    }
}

void Builder::reset_mode()
{
    for (size_t i = open_.size(); i-- > 0;)
    {
        const bool last = i == 0;
        const int  n = last && fragment_context_ >= 0 ? fragment_context_ : open_[i];
        if (is(n, "td th") && !last) { mode_ = Mode::InCell; return; }
        if (is(n, "tr")) { mode_ = Mode::InRow; return; }
        if (is(n, "tbody thead tfoot")) { mode_ = Mode::InTableBody; return; }
        if (is(n, "caption")) { mode_ = Mode::InCaption; return; }
        if (is(n, "colgroup")) { mode_ = Mode::InColumnGroup; return; }
        if (is(n, "table")) { mode_ = Mode::InTable; return; }
        if (is(n, "template")) { mode_ = template_modes_.back(); return; }
        if (is(n, "head") && !last) { mode_ = Mode::InHead; return; }
        if (is(n, "body")) { mode_ = Mode::InBody; return; }
        if (is(n, "frameset")) { mode_ = Mode::InFrameset; return; }
        if (is(n, "html")) { mode_ = head_ < 0 ? Mode::BeforeHead : Mode::AfterHead; return; }
    }
    mode_ = Mode::InBody;
}

void Builder::context(Ns ns, std::string_view name)
{
    fragment_context_ = create(std::string(name), {}, ns);
    const int root = create("html", {}, Ns::Html);
    insert(0, -1, root);
    open_.push_back(root);
    if (ns == Ns::Html)
    {
        if (name == "title" || name == "textarea")
            tok_.set_content(Content::Rcdata, "");
        else if (in(name, "style xmp iframe noembed noframes"))
            tok_.set_content(Content::Rawtext, "");
        else if (name == "script")
            tok_.set_content(Content::ScriptData, "");
        else if (name == "plaintext")
            tok_.set_content(Content::Plaintext, "");
        else if (name == "template")
            template_modes_.push_back(Mode::InTemplate);
        else if (name == "form")
            form_ = fragment_context_;
    }
    reset_mode();
}

void Builder::run()
{
    Token t;
    while (!stopped_)
    {
        tok_.set_cdata_allowed(!open_.empty() && node(adjusted_current()).ns != Ns::Html);
        tok_.next(t);
        if (skip_lf_)
        {
            skip_lf_ = false;
            if ((t.type == Tok::Space || t.type == Tok::Text) && t.data[0] == '\n')
            {
                t.data.erase(0, 1);
                if (t.data.empty())
                    continue;
            }
        }
        // XHTML: <x/> closes x. (A void element needs no help, and </br>
        // would add a second one.)
        bool close = false;
        std::string name;
        if (t.type == Tok::StartTag)
        {
            if (t.name == "html")
            {
                const std::string* ns = nullptr;
                for (const Attr& a : t.attrs)
                    if (a.name == "xmlns")
                        ns = &a.value;
                if (ns && *ns == "http://www.w3.org/1999/xhtml")
                    dom_.xhtml = true;
            }
            const bool foreign_tag = in(t.name, "svg math") ||
                                     (!open_.empty() && node(adjusted_current()).ns != Ns::Html);
            close = t.self_closing && dom_.xhtml && !foreign_tag && !in(t.name, kVoid) && !in(t.name, "html body image");
            if (close)
                name = t.name;
        }
        while (!dispatch(t))
        {
        }
        if (close && !stopped_)
        {
            tok_.set_content(Content::Data, "");
            skip_lf_ = false;
            t = Token();
            t.type = Tok::EndTag;
            t.name = name;
            while (!dispatch(t))
            {
            }
        }
    }
}

bool Builder::dispatch(Token& t)
{
    if (open_.empty() || t.type == Tok::Eof)
        return run_mode(mode_, t);
    const int  n = adjusted_current();
    const Node& e = node(n);
    if (e.ns == Ns::Html)
        return run_mode(mode_, t);
    const bool chars = t.type == Tok::Space || t.type == Tok::Text || t.type == Tok::Null;
    const bool start = t.type == Tok::StartTag;
    if (mathml_text_point(n) && (chars || (start && !in(t.name, "mglyph malignmark"))))
        return run_mode(mode_, t);
    if (e.ns == Ns::MathMl && e.name == "annotation-xml" && start && t.name == "svg")
        return run_mode(mode_, t);
    if (html_point(n) && (start || chars))
        return run_mode(mode_, t);
    return foreign(t);
}

bool Builder::run_mode(Mode m, Token& t)
{
    switch (m)
    {
    case Mode::Initial: return initial(t);
    case Mode::BeforeHtml: return before_html(t);
    case Mode::BeforeHead: return before_head(t);
    case Mode::InHead: return in_head(t);
    case Mode::InHeadNoscript: return in_head_noscript(t);
    case Mode::AfterHead: return after_head(t);
    case Mode::InBody: return in_body(t);
    case Mode::Text: return text_mode(t);
    case Mode::InTable: return in_table(t);
    case Mode::InTableText: return in_table_text(t);
    case Mode::InCaption: return in_caption(t);
    case Mode::InColumnGroup: return in_column_group(t);
    case Mode::InTableBody: return in_table_body(t);
    case Mode::InRow: return in_row(t);
    case Mode::InCell: return in_cell(t);
    case Mode::InTemplate: return in_template(t);
    case Mode::AfterBody: return after_body(t);
    case Mode::InFrameset: return in_frameset(t);
    case Mode::AfterFrameset: return after_frameset(t);
    case Mode::AfterAfterBody:
    case Mode::AfterAfterFrameset: return after_after(t);
    }
    return true;
}

bool Builder::foreign(Token& t)
{
    switch (t.type)
    {
    case Tok::Null: insert_text("\xEF\xBF\xBD"); return true;
    case Tok::Space: insert_text(t.data); return true;
    case Tok::Text:
        insert_text(t.data);
        frameset_ok_ = false;
        return true;
    case Tok::Comment: add_comment(t); return true;
    case Tok::Doctype: return true;
    default: break;
    }
    bool breaks_out = false;
    if (t.type == Tok::StartTag)
    {
        breaks_out = in(t.name, "b big blockquote body br center code dd div dl dt em embed h1 h2 h3 h4 h5 h6 "
                                "head hr i img li listing menu meta nobr ol p pre ruby s small span strong "
                                "strike sub sup table tt u ul var");
        if (t.name == "font")
            for (const Attr& a : t.attrs)
                breaks_out = breaks_out || in(a.name, "color face size");
    }
    else if (t.type == Tok::EndTag)
        breaks_out = t.name == "br" || t.name == "p";
    if (breaks_out)
    {
        while (!open_.empty() && node(current()).ns != Ns::Html && !mathml_text_point(current()) &&
               !html_point(current()))
            pop();
        return run_mode(mode_, t);
    }
    if (t.type == Tok::StartTag)
    {
        const Ns    ns = node(adjusted_current()).ns;
        std::string name = t.name;
        adjust_case(ns, name, t.attrs);
        insert_element(name, t.attrs, ns);
        if (t.self_closing)
            pop();
        return true;
    }
    // An end tag.
    for (size_t i = open_.size() - 1; i > 0;)
    {
        if (lowered(node(open_[i]).name) == t.name)
        {
            pop_until_node(open_[i]);
            return true;
        }
        --i;
        if (node(open_[i]).ns == Ns::Html)
            return run_mode(mode_, t);
    }
    return true;
}

bool Builder::initial(Token& t)
{
    if (t.type == Tok::Space)
        return true;
    if (t.type == Tok::Comment)
    {
        add_comment(t, 0);
        return true;
    }
    mode_ = Mode::BeforeHtml;
    if (t.type != Tok::Doctype)
    {
        dom_.quirks = true;
        return false;
    }
    const int n = new_node(Kind::Doctype);
    node(n).name = t.name;
    if (t.has_public)
        node(n).attrs.push_back({ "public", t.public_id });
    if (t.has_system)
        node(n).attrs.push_back({ "system", t.system_id });
    insert(0, -1, n);
    dom_.quirks = t.force_quirks || t.name != "html" || (t.has_public && quirks_public(lowered(t.public_id), t.has_system)) ||
                  (t.has_system && lowered(t.system_id) == "http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd");
    return true;
}

bool Builder::before_html(Token& t)
{
    switch (t.type)
    {
    case Tok::Doctype:
    case Tok::Space: return true;
    case Tok::Comment: add_comment(t, 0); return true;
    case Tok::StartTag:
        if (t.name == "html")
        {
            const int n = create("html", t.attrs, Ns::Html);
            insert(0, -1, n);
            open_.push_back(n);
            mode_ = Mode::BeforeHead;
            return true;
        }
        break;
    case Tok::EndTag:
        if (!in(t.name, "head body html br"))
            return true;
        break;
    default: break;
    }
    const int n = create("html", {}, Ns::Html);
    insert(0, -1, n);
    open_.push_back(n);
    mode_ = Mode::BeforeHead;
    return false;
}

bool Builder::before_head(Token& t)
{
    switch (t.type)
    {
    case Tok::Doctype:
    case Tok::Space: return true;
    case Tok::Comment: add_comment(t); return true;
    case Tok::StartTag:
        if (t.name == "html")
            return in_body(t);
        if (t.name == "head")
        {
            head_ = insert_element(t);
            mode_ = Mode::InHead;
            return true;
        }
        break;
    case Tok::EndTag:
        if (!in(t.name, "head body html br"))
            return true;
        break;
    default: break;
    }
    head_ = insert_named("head");
    mode_ = Mode::InHead;
    return false;
}

bool Builder::in_head(Token& t)
{
    switch (t.type)
    {
    case Tok::Space: insert_text(t.data); return true;
    case Tok::Comment: add_comment(t); return true;
    case Tok::Doctype: return true;
    case Tok::StartTag:
        if (t.name == "html")
            return in_body(t);
        if (in(t.name, "base basefont bgsound link meta"))
        {
            insert_element(t);
            pop();
            return true;
        }
        if (t.name == "title")
        {
            raw_element(t, Content::Rcdata);
            return true;
        }
        if (in(t.name, "noframes style"))
        {
            raw_element(t, Content::Rawtext);
            return true;
        }
        if (t.name == "noscript")
        {
            insert_element(t);
            mode_ = Mode::InHeadNoscript;
            return true;
        }
        if (t.name == "script")
        {
            raw_element(t, Content::ScriptData);
            return true;
        }
        if (t.name == "template")
        {
            insert_element(t);
            formatting_.push_back(-1);
            frameset_ok_ = false;
            mode_ = Mode::InTemplate;
            template_modes_.push_back(Mode::InTemplate);
            return true;
        }
        if (t.name == "head")
            return true;
        break;
    case Tok::EndTag:
        if (t.name == "head")
        {
            pop();
            mode_ = Mode::AfterHead;
            return true;
        }
        if (t.name == "template")
        {
            if (in_stack("template") < 0)
                return true;
            while (current_is("caption colgroup dd dt li optgroup option p rb rp rt rtc tbody td tfoot th thead tr"))
                pop();
            pop_until("template");
            clear_to_marker();
            template_modes_.pop_back();
            reset_mode();
            return true;
        }
        if (!in(t.name, "body html br"))
            return true;
        break;
    default: break;
    }
    pop();
    mode_ = Mode::AfterHead;
    return false;
}

bool Builder::in_head_noscript(Token& t)
{
    switch (t.type)
    {
    case Tok::Doctype: return true;
    case Tok::Space:
    case Tok::Comment: return in_head(t);
    case Tok::StartTag:
        if (t.name == "html")
            return in_body(t);
        if (in(t.name, "basefont bgsound link meta noframes style"))
            return in_head(t);
        if (in(t.name, "head noscript"))
            return true;
        break;
    case Tok::EndTag:
        if (t.name == "noscript")
        {
            pop();
            mode_ = Mode::InHead;
            return true;
        }
        if (t.name != "br")
            return true;
        break;
    default: break;
    }
    pop();
    mode_ = Mode::InHead;
    return false;
}

bool Builder::after_head(Token& t)
{
    switch (t.type)
    {
    case Tok::Space: insert_text(t.data); return true;
    case Tok::Comment: add_comment(t); return true;
    case Tok::Doctype: return true;
    case Tok::StartTag:
        if (t.name == "html")
            return in_body(t);
        if (t.name == "body")
        {
            insert_element(t);
            frameset_ok_ = false;
            mode_ = Mode::InBody;
            return true;
        }
        if (t.name == "frameset")
        {
            insert_element(t);
            mode_ = Mode::InFrameset;
            return true;
        }
        if (in(t.name, "base basefont bgsound link meta noframes script style template title"))
        {
            const int head = head_;
            open_.push_back(head);
            const bool done = in_head(t);
            remove_open(head);
            return done;
        }
        if (t.name == "head")
            return true;
        break;
    case Tok::EndTag:
        if (t.name == "template")
            return in_head(t);
        if (!in(t.name, "body html br"))
            return true;
        break;
    default: break;
    }
    insert_named("body");
    mode_ = Mode::InBody;
    return false;
}

bool Builder::in_body(Token& t)
{
    switch (t.type)
    {
    case Tok::Null:
    case Tok::Doctype: return true;
    case Tok::Space:
        reconstruct();
        insert_text(t.data);
        return true;
    case Tok::Text:
        reconstruct();
        insert_text(t.data);
        frameset_ok_ = false;
        return true;
    case Tok::Comment: add_comment(t); return true;
    case Tok::StartTag: return in_body_start(t);
    case Tok::EndTag: return in_body_end(t);
    case Tok::Eof:
        if (!template_modes_.empty())
            return in_template(t);
        stopped_ = true;
        return true;
    }
    return true;
}

bool Builder::in_body_start(Token& t)
{
    const std::string& n = t.name;
    auto merge = [this, &t](int e) {
        for (const Attr& a : t.attrs)
            if (!node(e).attr(a.name))
                node(e).attrs.push_back(a);
    };
    if (n == "html")
    {
        if (in_stack("template") < 0 && !open_.empty())
            merge(open_.front());
        return true;
    }
    if (in(n, "base basefont bgsound link meta noframes script style template title"))
        return in_head(t);
    if (n == "body")
    {
        if (open_.size() >= 2 && is(open_[1], "body") && in_stack("template") < 0)
        {
            frameset_ok_ = false;
            merge(open_[1]);
        }
        return true;
    }
    if (n == "frameset")
    {
        if (open_.size() < 2 || !is(open_[1], "body") || !frameset_ok_)
            return true;
        detach(open_[1]);
        open_.resize(1);
        insert_element(t);
        mode_ = Mode::InFrameset;
        return true;
    }
    if (in(n, "address article aside blockquote center details dialog dir div dl fieldset figcaption figure "
              "footer header hgroup main menu nav ol p search section summary ul"))
    {
        close_p();
        insert_element(t);
        return true;
    }
    if (in(n, kHeadings))
    {
        close_p();
        if (current_is(kHeadings))
            pop();
        insert_element(t);
        return true;
    }
    if (in(n, "pre listing"))
    {
        close_p();
        insert_element(t);
        skip_lf_ = true;
        frameset_ok_ = false;
        return true;
    }
    if (n == "form")
    {
        const bool templated = in_stack("template") >= 0;
        if (form_ >= 0 && !templated)
            return true;
        close_p();
        const int f = insert_element(t);
        if (!templated)
            form_ = f;
        return true;
    }
    if (in(n, "li dd dt"))
    {
        frameset_ok_ = false;
        const char* closes = n == "li" ? "li" : "dd dt";
        for (size_t i = open_.size(); i-- > 0;)
        {
            const int e = open_[i];
            if (is(e, closes))
            {
                const std::string found = node(e).name;
                implied(found.c_str());
                pop_until(found.c_str());
                break;
            }
            if (node(e).ns == Ns::Html ? in(node(e).name, kSpecial) && !is(e, "address div p")
                                       : mathml_text_point(e) || html_point(e))
                break;
        }
        close_p();
        insert_element(t);
        return true;
    }
    if (n == "plaintext")
    {
        close_p();
        insert_element(t);
        tok_.set_content(Content::Plaintext, "");
        return true;
    }
    if (n == "button")
    {
        if (has_in_scope("button"))
        {
            implied();
            pop_until("button");
        }
        reconstruct();
        insert_element(t);
        frameset_ok_ = false;
        return true;
    }
    if (n == "a")
    {
        const int open = formatting_named("a");
        if (open >= 0)
        {
            Token end;
            end.type = Tok::EndTag;
            end.name = "a";
            adoption(end);
            formatting_.erase(std::remove(formatting_.begin(), formatting_.end(), open), formatting_.end());
            remove_open(open);
        }
        reconstruct();
        push_formatting(insert_element(t));
        return true;
    }
    if (in(n, "b big code em font i s small strike strong tt u"))
    {
        reconstruct();
        push_formatting(insert_element(t));
        return true;
    }
    if (n == "nobr")
    {
        reconstruct();
        if (has_in_scope("nobr"))
        {
            Token end;
            end.type = Tok::EndTag;
            end.name = "nobr";
            adoption(end);
            reconstruct();
        }
        push_formatting(insert_element(t));
        return true;
    }
    if (in(n, "applet marquee object"))
    {
        reconstruct();
        insert_element(t);
        formatting_.push_back(-1);
        frameset_ok_ = false;
        return true;
    }
    if (n == "table")
    {
        if (!dom_.quirks)
            close_p();
        insert_element(t);
        frameset_ok_ = false;
        mode_ = Mode::InTable;
        return true;
    }
    if (in(n, "area br embed img keygen wbr"))
    {
        reconstruct();
        insert_element(t);
        pop();
        frameset_ok_ = false;
        return true;
    }
    if (n == "input")
    {
        if (fragment_context_ >= 0 && is(fragment_context_, "select"))
            return true;
        if (has_in_scope("select"))
            pop_until("select");
        reconstruct();
        insert_element(t);
        pop();
        bool hidden = false;
        for (const Attr& a : t.attrs)
            hidden = hidden || (a.name == "type" && lowered(a.value) == "hidden");
        if (!hidden)
            frameset_ok_ = false;
        return true;
    }
    if (in(n, "param source track"))
    {
        insert_element(t);
        pop();
        return true;
    }
    if (n == "hr")
    {
        close_p();
        if (has_in_scope("select"))
            implied();
        insert_element(t);
        pop();
        frameset_ok_ = false;
        return true;
    }
    if (n == "image")
    {
        t.name = "img";
        return false;
    }
    if (n == "textarea")
    {
        raw_element(t, Content::Rcdata);
        skip_lf_ = true;
        frameset_ok_ = false;
        return true;
    }
    if (n == "xmp")
    {
        close_p();
        reconstruct();
        frameset_ok_ = false;
        raw_element(t, Content::Rawtext);
        return true;
    }
    if (in(n, "iframe noembed"))
    {
        if (n == "iframe")
            frameset_ok_ = false;
        raw_element(t, Content::Rawtext);
        return true;
    }
    if (n == "select")
    {
        if (fragment_context_ >= 0 && is(fragment_context_, "select"))
            return true;
        if (has_in_scope("select"))
        {
            pop_until("select");
            return true;
        }
        reconstruct();
        insert_element(t);
        frameset_ok_ = false;
        return true;
    }
    if (in(n, "optgroup option"))
    {
        if (has_in_scope("select"))
            implied(n == "option" ? "optgroup" : "");
        else if (current_is("option"))
            pop();
        reconstruct();
        insert_element(t);
        return true;
    }
    if (in(n, "rb rtc rp rt"))
    {
        if (has_in_scope("ruby"))
            implied(in(n, "rp rt") ? "rtc" : "");
        insert_element(t);
        return true;
    }
    if (in(n, "math svg"))
    {
        reconstruct();
        const Ns ns = n == "svg" ? Ns::Svg : Ns::MathMl;
        std::string name = n;
        adjust_case(ns, name, t.attrs);
        insert_element(name, t.attrs, ns);
        if (t.self_closing)
            pop();
        return true;
    }
    if (in(n, "caption col colgroup frame head tbody td tfoot th thead tr"))
        return true;
    reconstruct();
    insert_element(t);
    return true;
}

bool Builder::in_body_end(Token& t)
{
    const std::string& n = t.name;
    if (n == "template")
        return in_head(t);
    if (in(n, "body html"))
    {
        if (!has_in_scope("body"))
            return true;
        mode_ = Mode::AfterBody;
        return n == "body";
    }
    if (in(n, "address article aside blockquote button center details dialog dir div dl fieldset figcaption "
              "figure footer header hgroup listing main menu nav ol pre search section select summary ul"))
    {
        if (has_in_scope(n.c_str()))
        {
            implied();
            pop_until(n.c_str());
        }
        return true;
    }
    if (n == "form")
    {
        if (in_stack("template") < 0)
        {
            const int f = form_;
            form_ = -1;
            if (f < 0 || !node_in_scope(f))
                return true;
            implied();
            remove_open(f);
        }
        else if (has_in_scope("form"))
        {
            implied();
            pop_until("form");
        }
        return true;
    }
    if (n == "p")
    {
        if (!has_in_scope("p", Scope::Button))
            insert_named("p");
        close_p();
        return true;
    }
    if (in(n, "li dd dt"))
    {
        if (has_in_scope(n.c_str(), n == "li" ? Scope::ListItem : Scope::Default))
        {
            implied(n.c_str());
            pop_until(n.c_str());
        }
        return true;
    }
    if (in(n, kHeadings))
    {
        if (has_in_scope(kHeadings))
        {
            implied();
            pop_until(kHeadings);
        }
        return true;
    }
    if (in(n, "a b big code em font i nobr s small strike strong tt u"))
    {
        adoption(t);
        return true;
    }
    if (in(n, "applet marquee object"))
    {
        if (has_in_scope(n.c_str()))
        {
            implied();
            pop_until(n.c_str());
            clear_to_marker();
        }
        return true;
    }
    if (n == "br")
    {
        reconstruct();
        insert_named("br");
        pop();
        frameset_ok_ = false;
        return true;
    }
    any_other_end_tag(t);
    return true;
}

bool Builder::text_mode(Token& t)
{
    if (t.type == Tok::Text || t.type == Tok::Space)
    {
        insert_text(t.data);
        return true;
    }
    pop();
    mode_ = original_;
    return t.type != Tok::Eof;
}

bool Builder::in_table_anything(Token& t)
{
    foster_ = true;
    const bool done = in_body(t);
    foster_ = false;
    return done;
}

bool Builder::in_table(Token& t)
{
    switch (t.type)
    {
    case Tok::Space:
    case Tok::Text:
    case Tok::Null:
        if (!current_is("table tbody template tfoot thead tr"))
            break;
        table_text_.clear();
        table_text_solid_ = false;
        original_ = mode_;
        mode_ = Mode::InTableText;
        return false;
    case Tok::Comment: add_comment(t); return true;
    case Tok::Doctype: return true;
    case Tok::StartTag:
        if (t.name == "caption")
        {
            clear_to("table template html");
            formatting_.push_back(-1);
            insert_element(t);
            mode_ = Mode::InCaption;
            return true;
        }
        if (t.name == "colgroup")
        {
            clear_to("table template html");
            insert_element(t);
            mode_ = Mode::InColumnGroup;
            return true;
        }
        if (t.name == "col")
        {
            clear_to("table template html");
            insert_named("colgroup");
            mode_ = Mode::InColumnGroup;
            return false;
        }
        if (in(t.name, "tbody tfoot thead"))
        {
            clear_to("table template html");
            insert_element(t);
            mode_ = Mode::InTableBody;
            return true;
        }
        if (in(t.name, "td th tr"))
        {
            clear_to("table template html");
            insert_named("tbody");
            mode_ = Mode::InTableBody;
            return false;
        }
        if (t.name == "table")
        {
            if (!has_in_scope("table", Scope::Table))
                return true;
            pop_until("table");
            reset_mode();
            return false;
        }
        if (in(t.name, "style script template"))
            return in_head(t);
        if (t.name == "input")
        {
            bool hidden = false;
            for (const Attr& a : t.attrs)
                hidden = hidden || (a.name == "type" && lowered(a.value) == "hidden");
            if (!hidden)
                break;
            insert_element(t);
            pop();
            return true;
        }
        if (t.name == "form")
        {
            if (in_stack("template") >= 0 || form_ >= 0)
                return true;
            form_ = insert_element(t);
            pop();
            return true;
        }
        break;
    case Tok::EndTag:
        if (t.name == "table")
        {
            if (!has_in_scope("table", Scope::Table))
                return true;
            pop_until("table");
            reset_mode();
            return true;
        }
        if (in(t.name, "body caption col colgroup html tbody td tfoot th thead tr"))
            return true;
        if (t.name == "template")
            return in_head(t);
        break;
    case Tok::Eof: return in_body(t);
    }
    return in_table_anything(t);
}

bool Builder::in_table_text(Token& t)
{
    if (t.type == Tok::Null)
        return true;
    if (t.type == Tok::Space || t.type == Tok::Text)
    {
        table_text_ += t.data;
        table_text_solid_ = table_text_solid_ || t.type == Tok::Text;
        return true;
    }
    if (table_text_solid_)
    {
        Token chars;
        chars.type = Tok::Text;
        chars.data = table_text_;
        in_table_anything(chars);
    }
    else
        insert_text(table_text_);
    mode_ = original_;
    return false;
}

bool Builder::in_caption(Token& t)
{
    const bool end_caption = t.type == Tok::EndTag && t.name == "caption";
    const bool other = (t.type == Tok::StartTag && in(t.name, "caption col colgroup tbody td tfoot th thead tr")) ||
                       (t.type == Tok::EndTag && t.name == "table");
    if (end_caption || other)
    {
        if (!has_in_scope("caption", Scope::Table))
            return true;
        implied();
        pop_until("caption");
        clear_to_marker();
        mode_ = Mode::InTable;
        return end_caption;
    }
    if (t.type == Tok::EndTag && in(t.name, "body col colgroup html tbody td tfoot th thead tr"))
        return true;
    return in_body(t);
}

bool Builder::in_column_group(Token& t)
{
    switch (t.type)
    {
    case Tok::Space: insert_text(t.data); return true;
    case Tok::Comment: add_comment(t); return true;
    case Tok::Doctype: return true;
    case Tok::StartTag:
        if (t.name == "html")
            return in_body(t);
        if (t.name == "col")
        {
            insert_element(t);
            pop();
            return true;
        }
        if (t.name == "template")
            return in_head(t);
        break;
    case Tok::EndTag:
        if (t.name == "colgroup")
        {
            if (current_is("colgroup"))
            {
                pop();
                mode_ = Mode::InTable;
            }
            return true;
        }
        if (t.name == "col")
            return true;
        if (t.name == "template")
            return in_head(t);
        break;
    case Tok::Eof: return in_body(t);
    default: break;
    }
    if (!current_is("colgroup"))
        return true;
    pop();
    mode_ = Mode::InTable;
    return false;
}

bool Builder::in_table_body(Token& t)
{
    const char* const context = "tbody tfoot thead template html";
    if (t.type == Tok::StartTag)
    {
        if (t.name == "tr")
        {
            clear_to(context);
            insert_element(t);
            mode_ = Mode::InRow;
            return true;
        }
        if (in(t.name, "th td"))
        {
            clear_to(context);
            insert_named("tr");
            mode_ = Mode::InRow;
            return false;
        }
    }
    if (t.type == Tok::EndTag && in(t.name, "tbody tfoot thead"))
    {
        if (!has_in_scope(t.name.c_str(), Scope::Table))
            return true;
        clear_to(context);
        pop();
        mode_ = Mode::InTable;
        return true;
    }
    if ((t.type == Tok::StartTag && in(t.name, "caption col colgroup tbody tfoot thead")) ||
        (t.type == Tok::EndTag && t.name == "table"))
    {
        if (!has_in_scope("tbody thead tfoot", Scope::Table))
            return true;
        clear_to(context);
        pop();
        mode_ = Mode::InTable;
        return false;
    }
    if (t.type == Tok::EndTag && in(t.name, "body caption col colgroup html td th tr"))
        return true;
    return in_table(t);
}

bool Builder::in_row(Token& t)
{
    const char* const context = "tr template html";
    auto leave = [this, context] {
        clear_to(context);
        pop();
        mode_ = Mode::InTableBody;
    };
    if (t.type == Tok::StartTag && in(t.name, "th td"))
    {
        clear_to(context);
        insert_element(t);
        mode_ = Mode::InCell;
        formatting_.push_back(-1);
        return true;
    }
    if (t.type == Tok::EndTag && t.name == "tr")
    {
        if (has_in_scope("tr", Scope::Table))
            leave();
        return true;
    }
    if ((t.type == Tok::StartTag && in(t.name, "caption col colgroup tbody tfoot thead tr")) ||
        (t.type == Tok::EndTag && t.name == "table"))
    {
        if (!has_in_scope("tr", Scope::Table))
            return true;
        leave();
        return false;
    }
    if (t.type == Tok::EndTag && in(t.name, "tbody tfoot thead"))
    {
        if (!has_in_scope(t.name.c_str(), Scope::Table) || !has_in_scope("tr", Scope::Table))
            return true;
        leave();
        return false;
    }
    if (t.type == Tok::EndTag && in(t.name, "body caption col colgroup html td th"))
        return true;
    return in_table(t);
}

bool Builder::in_cell(Token& t)
{
    auto close = [this] {
        implied();
        pop_until("td th");
        clear_to_marker();
        mode_ = Mode::InRow;
    };
    if (t.type == Tok::EndTag && in(t.name, "td th"))
    {
        if (!has_in_scope(t.name.c_str(), Scope::Table))
            return true;
        implied();
        pop_until(t.name.c_str());
        clear_to_marker();
        mode_ = Mode::InRow;
        return true;
    }
    if (t.type == Tok::StartTag && in(t.name, "caption col colgroup tbody td tfoot th thead tr"))
    {
        if (!has_in_scope("td th", Scope::Table))
            return true;
        close();
        return false;
    }
    if (t.type == Tok::EndTag && in(t.name, "body caption col colgroup html"))
        return true;
    if (t.type == Tok::EndTag && in(t.name, "table tbody tfoot thead tr"))
    {
        if (!has_in_scope(t.name.c_str(), Scope::Table))
            return true;
        close();
        return false;
    }
    return in_body(t);
}

bool Builder::in_template(Token& t)
{
    switch (t.type)
    {
    case Tok::Space:
    case Tok::Text:
    case Tok::Null:
    case Tok::Comment:
    case Tok::Doctype: return in_body(t);
    case Tok::StartTag:
    {
        if (in(t.name, "base basefont bgsound link meta noframes script style template title"))
            return in_head(t);
        Mode m = Mode::InBody;
        if (in(t.name, "caption colgroup tbody tfoot thead"))
            m = Mode::InTable;
        else if (t.name == "col")
            m = Mode::InColumnGroup;
        else if (t.name == "tr")
            m = Mode::InTableBody;
        else if (in(t.name, "td th"))
            m = Mode::InRow;
        template_modes_.pop_back();
        template_modes_.push_back(m);
        mode_ = m;
        return false;
    }
    case Tok::EndTag:
        if (t.name == "template")
            return in_head(t);
        return true;
    case Tok::Eof:
        if (in_stack("template") < 0)
        {
            stopped_ = true;
            return true;
        }
        pop_until("template");
        clear_to_marker();
        template_modes_.pop_back();
        reset_mode();
        return false;
    }
    return true;
}

bool Builder::after_body(Token& t)
{
    switch (t.type)
    {
    case Tok::Space: return in_body(t);
    case Tok::Comment: add_comment(t, open_.front()); return true;
    case Tok::Doctype: return true;
    case Tok::StartTag:
        if (t.name == "html")
            return in_body(t);
        break;
    case Tok::EndTag:
        if (t.name == "html")
        {
            if (fragment_context_ < 0)
                mode_ = Mode::AfterAfterBody;
            return true;
        }
        break;
    case Tok::Eof: stopped_ = true; return true;
    default: break;
    }
    mode_ = Mode::InBody;
    return false;
}

bool Builder::in_frameset(Token& t)
{
    switch (t.type)
    {
    case Tok::Space: insert_text(t.data); return true;
    case Tok::Comment: add_comment(t); return true;
    case Tok::StartTag:
        if (t.name == "html")
            return in_body(t);
        if (t.name == "frameset")
            insert_element(t);
        else if (t.name == "frame")
        {
            insert_element(t);
            pop();
        }
        else if (t.name == "noframes")
            return in_head(t);
        return true;
    case Tok::EndTag:
        if (t.name == "frameset" && open_.size() > 1)
        {
            pop();
            if (fragment_context_ < 0 && !current_is("frameset"))
                mode_ = Mode::AfterFrameset;
        }
        return true;
    case Tok::Eof: stopped_ = true; return true;
    default: return true;
    }
}

bool Builder::after_frameset(Token& t)
{
    switch (t.type)
    {
    case Tok::Space: insert_text(t.data); return true;
    case Tok::Comment: add_comment(t); return true;
    case Tok::StartTag:
        if (t.name == "html")
            return in_body(t);
        if (t.name == "noframes")
            return in_head(t);
        return true;
    case Tok::EndTag:
        if (t.name == "html")
            mode_ = Mode::AfterAfterFrameset;
        return true;
    case Tok::Eof: stopped_ = true; return true;
    default: return true;
    }
}

bool Builder::after_after(Token& t)
{
    const bool frames = mode_ == Mode::AfterAfterFrameset;
    switch (t.type)
    {
    case Tok::Comment: add_comment(t, 0); return true;
    case Tok::Doctype:
    case Tok::Space: return in_body(t);
    case Tok::StartTag:
        if (t.name == "html")
            return in_body(t);
        if (frames && t.name == "noframes")
            return in_head(t);
        break;
    case Tok::Eof: stopped_ = true; return true;
    default: break;
    }
    if (frames)
        return true;
    mode_ = Mode::InBody;
    return false;
}

} // namespace

Dom parse(const char* begin, const char* end)
{
    const std::string input = preprocess(begin, end);
    Dom dom;
    dom.nodes.reserve(input.size() / 24 + 16);
    Builder(dom, input).run();
    return dom;
}

Dom parse_fragment(const char* begin, const char* end, Ns context_ns, std::string_view context_name)
{
    const std::string input = preprocess(begin, end);
    Dom dom;
    Builder b(dom, input);
    b.context(context_ns, context_name);
    b.run();
    return dom;
}

} // namespace html
} // namespace doc
} // namespace dil
