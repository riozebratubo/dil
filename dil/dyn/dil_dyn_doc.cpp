// DIL v12 -- documents: JSON to a dil::dyn::Tree (dil_dyn.h).
//
//     { "type": "Column", "id": "main", "spacing": 8,
//       "font": { "pixelSize": 14 },                    // the same as "font.pixelSize"
//       "children": [
//         { "type": "Text", "text": "{@count} items" },  // a template over store keys
//         { "type": "Rectangle", "color": "@accent",     // a whole value from the store
//           "width": "100% - 16", "height": "12px" },
//         { "repeat": "@rows", "template": { "type": "Text", "text": "@.title" } },
//         { "type": "Button", "text": "Save", "onClicked": "save" } ] }
//
// A string beginning "@@" is the literal text after the first '@'.
//
// Nothing in a document runs: no expression is evaluated, a handler only names
// an action the app registered. A document that is wrong somewhere still
// builds -- a placeholder where a node could not be made, a property left as
// it was where its value did not fit -- and the report says where, by path.

#include "dil/dyn/dil_dyn.h"
#include "dil/runtime/dil_ascii.h"
#include "dil/runtime/dil_color.h"

#include <ctype.h>
#include <limits.h>
#include <stdlib.h>

#include <algorithm>

namespace dil {
namespace dyn {
namespace {

std::string trim(const std::string& s)
{
    size_t b = 0, e = s.size();
    while (b < e && isspace((unsigned char)s[b]))
        ++b;
    while (e > b && isspace((unsigned char)s[e - 1]))
        --e;
    return s.substr(b, e - b);
}

// "12", "12dp", "12px": the number, and whether it was pixels.
bool parse_length(const std::string& text, double& out, bool& px)
{
    const std::string s = trim(text);
    if (s.empty())
        return false;
    char*        end = nullptr;
    const double v   = strtod(s.c_str(), &end);
    if (end == s.c_str())
        return false;
    const std::string unit = trim(end);
    px = unit == "px";
    if (!px && !unit.empty() && unit != "dp")
        return false;
    out = v;
    return true;
}

// "50%", "100% - 16", "100% + 8px", "16": frac * available + off.
bool parse_size(const std::string& text, Value& out)
{
    const std::string s = trim(text);
    if (s == "fill")
    {
        out = Value::size_fill();
        return true;
    }
    if (s == "content")
    {
        out = Value::size_content();
        return true;
    }
    const size_t pct = s.find('%');
    if (pct == std::string::npos)
    {
        double v  = 0.0;
        bool   px = false;
        if (!parse_length(s, v, px))
            return false;
        out    = Value::size(0.0f, (float)v);
        out.px = px;
        return true;
    }
    char*        end  = nullptr;
    const double frac = strtod(s.c_str(), &end);
    if (end == s.c_str() || trim(s.substr(0, (size_t)(end - s.c_str()))) != trim(s.substr(0, pct)))
        return false;
    std::string rest = trim(s.substr(pct + 1));
    double      off  = 0.0;
    bool        px   = false;
    if (!rest.empty())
    {
        const char sign = rest[0];
        if (sign != '+' && sign != '-')
            return false;
        if (!parse_length(rest.substr(1), off, px))
            return false;
        if (sign == '-')
            off = -off;
    }
    out    = Value::size((float)(frac / 100.0), (float)off);
    out.px = px;
    return true;
}

std::string what_is(const json::Value& v)
{
    if (v.is_string())
        return "'" + v.str() + "'";
    return std::string("a ") + json::type_name(v.type());
}

} // namespace

bool convert(const json::Value& in, const PropDef& prop, Value& out, std::string& error)
{
    switch (prop.type)
    {
    case VType::Real:
    case VType::Int:
        if (in.is_number())
        {
            // An int property's number held to an int: to_int() is int64, and
            // narrowed as it was, 3000000000 came out -1294967296 (review
            // 2026-11-04b).
            if (prop.type == VType::Int)
            {
                const int64_t n = in.to_int();
                out = Value::integer(n > INT_MAX ? INT_MAX : n < INT_MIN ? INT_MIN : (int)n);
            }
            else
                out = Value::real(in.to_double());
            return true;
        }
        if (in.is_string() && prop.length)
        {
            double v  = 0.0;
            bool   px = false;
            if (parse_length(in.str(), v, px))
            {
                out    = Value::real(v);
                out.px = px;
                return true;
            }
        }
        error = what_is(in) + " is not " + (prop.length ? "a length" : "a number");
        return false;
    case VType::Bool:
        if (in.is_bool())
        {
            out = Value::boolean(in.to_bool());
            return true;
        }
        error = what_is(in) + " is not true or false";
        return false;
    case VType::String:
        if (in.is_string() || in.is_number() || in.is_bool())
        {
            out = Value::string(in.is_string() ? in.str() : in.dump());
            return true;
        }
        error = what_is(in) + " is not text";
        return false;
    case VType::Color:
    {
        Color c{};
        if (in.is_string() && color_from_string(in.str(), c))
        {
            out = Value::color_of(c);
            return true;
        }
        error = what_is(in) + " is not a colour";
        return false;
    }
    case VType::Size:
        if (in.is_number())
        {
            out = Value::size(0.0f, (float)in.to_double());
            return true;
        }
        if (in.is_string() && parse_size(in.str(), out))
            return true;
        error = what_is(in) + " is not a size (a number of dp, \"12px\", \"fill\", \"content\", \"100% - 16\")";
        return false;
    case VType::Enum:
        if (in.is_string())
        {
            std::string w = in.str();
            const size_t dot = w.rfind('.');
            if (dot != std::string::npos)
                w = w.substr(dot + 1);
            for (int i = 0; i < prop.enum_count; ++i)
                if (w == prop.enum_names[i])
                {
                    out = Value::enumerated(w);
                    return true;
                }
        }
        error = what_is(in) + " is not one of";
        for (int i = 0; i < prop.enum_count && i < 12; ++i)
            error += std::string(i ? ", " : " ") + prop.enum_names[i];
        return false;
    case VType::Image:
        if (in.is_string())
        {
            out = Value::image(in.str());
            return true;
        }
        error = what_is(in) + " is not an image's source";
        return false;
    }
    error = "a value this property does not take";
    return false;
}

std::string BuildReport::summary() const
{
    std::string s = std::to_string(nodes) + " node" + (nodes == 1 ? "" : "s");
    if (errors.empty())
        return s;
    // Nothing built (the network, the signature, not JSON): the reason alone.
    if (nodes == 0 && errors.size() == 1)
        return errors[0];
    s += ", " + std::to_string(errors.size()) + " error" + (errors.size() == 1 ? "" : "s") + ":";
    for (const std::string& e : errors)
        s += "\n  " + e;
    return s;
}

namespace {

struct Builder
{
    Tree&              tree;
    BuildReport&       report;
    const BuildLimits& limits;
    int                idx;
    std::string        path;

    std::string at(const std::string& key) const { return path.empty() ? key : path + "." + key; }
    void fail(const std::string& where, const std::string& msg)
    {
        report.errors.push_back((where.empty() ? std::string("(root)") : where) + ": " + msg);
    }

    void prop(const std::string& name, const json::Value& v)
    {
        // A group: "font": { "pixelSize": 14 } is "font.pixelSize".
        if (v.is_object())
        {
            for (const auto& m : v.members())
                prop(name + "." + m.first, m.second);
            return;
        }
        std::string err;
        if (v.is_string() && v.str().size() > 1 && v.str()[0] == '@' && v.str()[1] == '@')
        {
            set(name, json::Value(v.str().substr(1)));
            return;
        }
        if (v.is_string() && ((v.str().size() > 1 && v.str()[0] == '@') || v.str().find("{@") != std::string::npos))
        {
            if (!tree.bind(idx, name, v.str(), &err))
                fail(at(name), err);
            return;
        }
        set(name, v);
    }

    void set(const std::string& name, const json::Value& v)
    {
        const PropDef* p = find_prop(*tree.kind(idx), name);
        if (!p)
        {
            fail(at(name), "'" + std::string(tree.kind(idx)->name) + "' has no property '" + name + "'");
            return;
        }
        Value       val;
        std::string err;
        if (!convert(v, *p, val, err) || !tree.set(idx, name, val, &err))
            fail(at(name), err);
    }
};

bool is_handler(const std::string& key)
{
    return key.size() > 2 && key[0] == 'o' && key[1] == 'n' && isupper((unsigned char)key[2]);
}

bool over_limit(const std::string& err) { return err.compare(0, 10, "more than ") == 0; }

} // namespace

int build_node(Tree& tree, const json::Value& node, int parent, const std::string& path, BuildReport& report,
               int depth, const BuildLimits& limits)
{
    auto fail = [&](const std::string& where, const std::string& msg) {
        report.errors.push_back((where.empty() ? std::string("(root)") : where) + ": " + msg);
    };
    if (depth > limits.max_depth)
    {
        fail(path, "nested deeper than " + std::to_string(limits.max_depth));
        return -1;
    }
    if (!node.is_object())
    {
        fail(path, "a node is an object, not " + what_is(node));
        return tree.add_placeholder("?", parent);
    }
    const json::Value& type = node["type"];
    if (!type.is_string())
    {
        fail(path, "a node needs a \"type\"");
        return tree.add_placeholder("?", parent);
    }
    std::string err;
    const int   idx = tree.add(type.str(), parent, &err);
    if (idx < 0)
    {
        if (over_limit(err))
        {
            bool said = false;
            for (const std::string& e : report.errors)
                said = said || e.find(err) != std::string::npos;
            if (!said)
                fail(path, err);
            return -1;
        }
        fail(path.empty() ? "type" : path + ".type", err);
        return tree.add_placeholder(type.str(), parent);
    }
    ++report.nodes;

    Builder b{ tree, report, limits, idx, path };
    for (const auto& m : node.members())
    {
        const std::string& key = m.first;
        const json::Value& v   = m.second;
        if (key == "type" || key == "children")
            continue;
        if (key == "id")
        {
            if (v.is_string())
                tree.set_id(idx, v.str());
            else
                b.fail(b.at("id"), "an id is text");
        }
        else if (is_handler(key))
        {
            const std::string signal = std::string(1, (char)dil::ascii::lower((unsigned char)key[2])) + key.substr(3);
            if (!v.is_string())
                b.fail(b.at(key), "a handler names an action: \"" + key + "\": \"save\"");
            else if (!tree.on(idx, signal, v.str(), &err))
                b.fail(b.at(key), err);
        }
        else
            b.prop(key, v);
    }

    const json::Value& kids = node["children"];
    if (kids.is_null())
        return idx;
    if (!kids.is_array())
    {
        b.fail(b.at("children"), "children are an array");
        return idx;
    }
    if (!tree.kind(idx)->container)
    {
        b.fail(b.at("children"), "'" + type.str() + "' holds no children");
        return idx;
    }
    for (size_t i = 0; i < kids.size(); ++i)
    {
        const json::Value& c     = kids[i];
        const std::string  cpath = b.at("children[" + std::to_string(i) + "]");
        if (c.is_object() && c.has("repeat"))
        {
            const json::Value& key = c["repeat"];
            if (!key.is_string() || key.str().size() < 2 || key.str()[0] != '@')
                fail(cpath + ".repeat", "a repeat names a list: \"repeat\": \"@rows\"");
            else if (!tree.repeat(idx, key.str().substr(1), c["template"], &err))
                fail(cpath, err);
            continue;
        }
        if (build_node(tree, c, idx, cpath, report, depth + 1, limits) < 0 && tree.total_nodes() >= tree.max_nodes)
            break;
    }
    return idx;
}

std::unique_ptr<Tree> build(const json::Value& doc, BuildReport& report, Store* store, const BuildLimits& limits)
{
    if (!doc.is_object())
    {
        report.errors.push_back("(root): a document is one node, an object");
        return nullptr;
    }
    auto tree       = std::make_unique<Tree>(store);
    tree->max_nodes = limits.max_nodes;
    tree->max_depth = limits.max_depth;
    build_node(*tree, doc, -1, "", report, 1, limits);
    if (tree->size() == 0)
        tree->add_placeholder("document");
    return tree;
}

std::unique_ptr<Tree> build(const std::string& text, BuildReport& report, Store* store, const BuildLimits& limits)
{
    if (text.size() > limits.max_bytes)
    {
        report.errors.push_back("(document): " + std::to_string(text.size()) + " bytes, over the limit of " +
                                std::to_string(limits.max_bytes));
        return nullptr;
    }
    json::Options opt;
    opt.comments        = true;
    opt.trailing_commas = true;
    opt.max_depth       = std::max(128, limits.max_depth * 3 + 8);   // a node, its children, a group
    json::Value doc;
    json::Error err;
    if (!json::parse(text, doc, &err, opt))
    {
        report.errors.push_back("(document): line " + std::to_string(err.line) + ", column " +
                                std::to_string(err.column) + ": " + err.message);
        return nullptr;
    }
    return build(doc, report, store, limits);
}

std::unique_ptr<Tree> load_asset(const std::string& path, BuildReport& report, Store* store, const BuildLimits& limits)
{
    std::vector<uint8_t> bytes;
    if (!read_asset(path.c_str(), bytes))
    {
        report.errors.push_back("(document): no asset '" + path + "'");
        return nullptr;
    }
    return build(std::string(bytes.begin(), bytes.end()), report, store, limits);
}

} // namespace dyn
} // namespace dil
