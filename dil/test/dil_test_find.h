#pragma once

// DIL Test's selector engine (DIL Test layer 2). See
// dil_test_screen.h's Screen::find()/find_all().
//
// A selector is one or more compound parts joined by combinators:
//
//   #id          the element with that id, from dilc's --test-hooks id table
//                (a *named*, non-repeated element only -- one inside a `for`
//                or a Repeater has no single instance the table can name)
//   #card/save   `save` inside the instance `card`, and so on down
//   Button       an item of that type or of a component built on it, as
//                `is` -- a `MyButton : Button` matches `Button`; copies
//                in repeated blocks and views included
//   *            any item
//   Button{text='OK', checked=true}
//                ...whose properties read so: a component's declared ones, an
//                element's own (dil_reflect's element tables, lengths in dp),
//                or a Text's text. Values compare as text: 3, 0.5, true,
//                #RRGGBB, an enum value's name, a string without its quotes
//   :nth(n)      after a part: the n-th (0-based) of what that part matched,
//                in tree order -- `#list > Label:nth(3)` is the fourth
//   role:Kind    dil::a11y's AccessibleRole, spelled as Accessible.* spells it
//   name:'text'  Accessible.name, matched exactly
//   text:'text'  a dil::Text whose visible text is this, matched exactly
//
//   A > B        a B that is a child of an A
//   A B          a B anywhere under an A
//
// Everything but `#id` walks the live tree, skipping what is invisible or
// Accessible.ignored (and everything under it). Type names and `{prop=}` need
// a build with reflection (DIL_TEST_HOOKS or the preview): the generated
// constructors tag each item with its type names.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_reflect.h"

#include <string>
#include <vector>

namespace dil {
namespace test {

// One match, or none: what Screen::find() returns. A missing match is not a
// failure by itself -- it fails at the first use, so a chain like
// `s.find("#save").rect()` names the selector in its message rather than a
// null check somewhere else.
class Found
{
public:
    Found() = default;
    explicit Found(dil::Item* it, std::string selector = {})
        : item_(it), selector_(std::move(selector))
    {
    }

    bool valid() const { return item_ != nullptr; }
    explicit operator bool() const { return valid(); }

    dil::Item* item() const { return item_; }
    const std::string& selector() const { return selector_; }

    template <class T>
    T* as() const { return dynamic_cast<T*>(item_); }

    // Every one of these is a checked failure -- not a crash -- on a Found
    // that matched nothing, naming the selector: dil::test::fail() reports it
    // and the accessor returns a harmless default so the rest of the test
    // does not also fault.
    bool        visible() const;
    bool        enabled() const;
    dil::Rect   rect() const;     // screen px, as Item::frame already is
    std::string text() const;     // a dil::Text's own text, or "" otherwise

    // A property by name, as text (see `{prop=}` above), or "" when the item
    // has none of that name.
    std::string prop(const std::string& name) const;

private:
    dil::Item*  item_ = nullptr;
    std::string selector_;
};

// The element `id` names in `type_info` (dilc's --test-hooks id table), or
// null when `type_info` is null (the screen was not compiled with
// DIL_TEST_HOOKS -- see dil_add_test's DIL argument) or names nothing live.
// `card/save` goes through the instance `card`.
dil::Item* find_by_id(dil::Component& comp, const dil::TypeInfo* type_info, const std::string& id);

// The component an id path names (`card`, `card/inner`): an instance's, or
// null when the path names no instance.
dil::Component* find_component(dil::Component& comp, const std::string& id_path);

// `comp`'s whole live tree, walked for `selector` (see the grammar above).
// `scale` turns an element's length properties from px into dp for `{prop=}`.
dil::Item*              find_one(dil::Component& comp, const dil::TypeInfo* type_info,
                                  const std::string& selector, float scale = 1.0f);
std::vector<dil::Item*> find_all(dil::Component& comp, const std::string& selector,
                                  float scale = 1.0f);

// Kept for callers that only have an item: `#id` matches nothing here.
std::vector<dil::Item*> find_all(dil::Item& root, const dil::TypeInfo* type_info,
                                  const std::string& selector);

// Whether `selector` parses; `why` says what is wrong when it does not.
bool selector_ok(const std::string& selector, std::string* why = nullptr);

// A property of `it` by name, as text; false when it has none.
bool read_prop(const dil::Item* it, const std::string& name, std::string& out, float scale = 1.0f);

} // namespace test
} // namespace dil
