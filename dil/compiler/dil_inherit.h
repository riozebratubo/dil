// dilc - a component that is another component: `Name : Dialog { ... }`.
//
// The merge happens on the syntax tree, before anything else looks at it, so
// what comes out is an ordinary component: everything the base declares plus
// what the derived one adds, in one class, with nothing to pay at run time
// beyond the code the base's body already was.
#pragma once

#include <set>
#include <string>

#include "dil_ast.h"

namespace dilc {

// Merges `base` into `derived`, whose root was written as an instance of it:
//
//   properties, callbacks, functions, slots and constants   the base's, then the derived's
//   `title: "x"` on the root                                 the property's value in the merged
//                                                            component (through an alias, the
//                                                            element it points at)
//   `width: 300` and other root element properties           replace the base root's own
//   `onAccepted: { }`, `Component.onCompleted: { }`          added to the base's handlers, which
//                                                            they run after
//   `header: Item { }` and other slot values                 replace what the slot held
//   any other child                                          added to the base's default property
//                                                            (or to the root, when it has none)
//   `id: root` on the root                                   one more name for the merged root
//
// `base` is a fresh parse whose own base, if it has one, is already merged in.
// `structs` names the value types in scope, so a slot value written as a struct
// literal can be told from an element. Returns false with the reasons in
// `diags` when the two do not fit together.
bool inherit(Component& derived, Component& base, const std::set<std::string>& structs,
             Diags& diags);

} // namespace dilc
