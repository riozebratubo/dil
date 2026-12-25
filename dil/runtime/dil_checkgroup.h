// DIL - exclusive checkable controls: what a ButtonGroup needs that no single
// control can do by itself.
//
// A CheckBox, a RadioButton or a checkable Button is a DIL component, and two
// of them are different C++ classes with nothing in common: one cannot uncheck
// the other. So each tells this registry about itself -- what it is, where it
// is, which group it belongs to, and how to set its `checked` -- and the
// registry keeps one of them checked at a time. A screen with no checkable
// control links none of it.
//
// Everything here is called from the `native { }` blocks in
// dil/controls/common/*.dil; nothing else uses it.
#pragma once

#include "dil/runtime/dil.h"

namespace dil {

// ---- the control's side ----------------------------------------------------

// Said once the control has been built, and again whenever its `checked`,
// `autoExclusive` or `group` changes. `self` identifies it here; `set` is how
// the registry unchecks it; `item` is the item it contributes, whose parent
// decides who its siblings are.
void check_sync(void* self, Instance* inst, const Item* item,
                void (*set)(void*, bool), bool checked, bool auto_exclusive,
                HandleRef group);

// Said when the control is clicked, whether or not `checked` changed: it is
// what a group's `clicked` reports.
void check_clicked(void* self);

// Whether a tap must leave the control checked: it is checked and answers for
// an exclusive set -- an exclusive ButtonGroup, or `autoExclusive` with no
// group -- which keeps one on. AbstractButton::nextCheckState, which
// only toggles a button that is not the set's checked one.
bool check_locked(void* self);

// Whether the control that contributes `other` is one of the same exclusive
// set as `self` -- the members of its exclusive ButtonGroup, or its
// `autoExclusive` siblings: where an arrow key on one of a set may go.
bool check_peer(void* self, const Item* other);

void check_leave(void* self);

// ---- the group's side ------------------------------------------------------

// A ButtonGroup says how to write what it shows. `set_button` takes the
// handle of the checked control (a null handle for none), `set_state` takes 0
// unchecked, 1 partially checked, 2 checked, and `clicked` is given whichever
// control was clicked. An exclusive group that finds several of its members
// on -- they joined before it did, or it has just become exclusive -- keeps
// the last of them on and turns the rest off.
void group_sync(void* self, Instance* inst,
                void (*set_button)(void*, HandleRef),
                void (*set_state)(void*, int),
                void (*clicked)(void*, HandleRef),
                bool exclusive);

void group_leave(void* self);

// `group.checkAll()` and friends: set every control of a group. Checking all
// of an exclusive group does nothing, as writing its checkState does not.
void group_check_all(void* self, bool on);

// `group.checkState` written: setCheckState. In a group that is not
// exclusive, 2 checks every control and 0 unchecks them; 1, an exclusive
// group, or the state the group already shows (its own write, from what its
// controls say) changes nothing.
void group_write_state(void* self, int state);

} // namespace dil
