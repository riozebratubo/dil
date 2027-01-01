// DIL - the accessibility tree: Accessible.* attached properties, walked into
// a flat list a platform bridge can hand to TalkBack (Android) or its own
// inspector (the preview).
//
// Only an item that writes Accessible.* gets a dil::AccessibleAttached at
// all -- see dil_ast.h's has_accessible and dilc's kAccessible table -- so a
// screen that never mentions Accessible pays nothing beyond the one null
// pointer every Item already carries. This module is the other half: turning
// however many of those are scattered through a live tree into one list, in
// tree order, that a host walks without knowing a single DIL C++ type.
//
// It is ordinary runtime code, built into both the device app and the
// preview (unlike dil_reflect.h, which only preview builds compile), because
// TalkBack needs the tree on-device at run time, not just in a tool.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "dil/runtime/dil.h"

namespace dil {

// Accessible.role's values. Chosen to cover dil/controls/common's own
// controls and Android's AccessibilityNodeInfo class-name conventions
// (dil_a11y.cpp's Java bridge maps each to one), not every
// Accessible.Role -- a control this does not fit still gets a sensible
// fallback (None -> a plain view) rather than an error.
enum class AccessibleRole : uint8_t
{
    None,
    Button,
    CheckBox,
    RadioButton,
    Switch,
    StaticText,
    EditableText,
    Image,
    Slider,
    ProgressBar,
    ComboBox,
    Link,
    Header,
    ListItem,
    // Accessible.AlertMessage: a message the app puts up on its own (a
    // toast, a snackbar). It is read like StaticText, and when one appears or
    // its text changes, a screen reader says it without being moved to it
    // (Change::announce below; ToastManager's bubble is one).
    AlertMessage,
    // One of a set of tabs or destinations (a TabButton, a NavigationItem),
    // a row of a menu, a dialog (its name is its title) and a list of things
    // one of which is current (a CodeView's lines). Added at the end, so the
    // numbers a host was built with still mean what they did: tabs and menu
    // rows read as plain buttons, and a dialog was not said to be one
    // (controls review 2026-12-25c).
    PageTab,
    MenuItem,
    Dialog,
    List,
};

// What an element with Accessible.* on it carries. Held by pointer on the
// Item (see dil.h's `accessible` field), instantiated only when dilc found
// Accessible.* written -- see kAccessible in dil_sema.cpp and has_accessible
// in dil_ast.h.
struct AccessibleAttached
{
    AccessibleRole role = AccessibleRole::None;
    std::string    name;
    std::string    description;
    bool           checkable = false;
    bool           checked   = false;

    // Accessible.ignored: true removes this item, and everything under it,
    // from the tree -- a decorative element that would otherwise say nothing
    // useful, the way Accessible.ignored works.
    bool           ignored = false;

    // Set by a control's own layout, never by a .dil: something is drawn over
    // the item, so it is not there to read or to tap -- an EditableToolBar's
    // piece under the end items pinned over a row too long for the bar
    // (controls audit 2027-01-01g). Left out of the tree as `ignored` is.
    bool           covered = false;
};

namespace a11y {

// One node of the flattened tree, parents before children -- the same
// ordering dil_reflect.h's ElementInfo uses, for the same reason: a host
// walks it once, forward, and always sees a parent before what it holds.
struct Node
{
    int            parent = -1;   // index into the same list, or -1 for a root
    AccessibleRole role   = AccessibleRole::None;
    std::string    name;
    std::string    description;
    bool           checkable = false;
    bool           checked   = false;
    bool           enabled   = true;
    bool           clickable = false;   // it (or something it holds) takes a tap
    // A Slider: a screen reader's adjust (TalkBack's swipe up or down,
    // VoiceOver's increment) steps it, through the keys the control already
    // takes (adjust_item() below). Not clickable: a double tap was a tap in
    // its middle, which set a Slider to half and the TimePicker's dial to 12.
    bool           adjustable = false;
    bool           focused   = false;   // keys reach it (Item::active_focus())
    Rect           bounds{};            // screen pixels -- Item::frame's own space

    std::vector<int> children;

    // Where it came from, for the walk's own bookkeeping (not compared, never
    // dereferenced by a host): the item, and for a node in an overlay layer
    // the layer and the control that opened it.
    const Item*  item   = nullptr;
    const void*  layer  = nullptr;
    const Item*  opener = nullptr;
};

// What changed in the panes a screen reader moves between, from one rebuild to
// the next: a popup, menu or drawer opened -- `focus` is its
// first node, which accessibility focus should move to, and `pane` what to
// announce -- or the top one closed, and `focus` is the node of the control
// that opened it. -1: leave focus where it is.
struct Change
{
    bool        opened = false;
    bool        closed = false;
    int         focus  = -1;
    std::string pane;
    // What a screen reader should say now without moving its focus: the text
    // of each AlertMessage node that appeared or changed its text since the
    // last rebuild, joined with ". ". Empty for none.
    std::string announce;
    // Nothing but where nodes are changed (a scroll, a page sliding in), by a
    // whole pixel or more: rebuild() still answers true, since a host that
    // keeps the bounds it was handed (Android's) must be handed them again.
    bool        moved = false;
};

// Walks `root`'s live tree -- every Item it holds, recursively, through
// child_list() the way the tab chain does -- into a flat, screen-order list.
// Only items that write Accessible.* become nodes; everything else is
// transparent, so a plain Rectangle wrapping a Button contributes nothing of
// its own but does not block the Button underneath. An invisible item
// (laid_out() false) and anything under Accessible.ignored: true are left
// out, tree and all.
//
// What is open over the page -- a Popup, Menu, Drawer, ToolTip, a combo
// box's list, each a tree dil::overlay draws rather than one its written
// parent holds -- comes after the page, each layer's nodes as roots of their
// own, topmost last -- each one opened from inside `root` (a Window's content
// reads its own). While a modal one is up, the page and every layer under it
// are left out, so swiping cannot leave it.
std::vector<Node> tree(Item& root);

// Rebuilds from `root`; returns true when the result differs from what was
// in `out` (node count, order, any name/description/role/state -- not bounds
// alone, which move every time something scrolls and would otherwise thrash
// a host into re-announcing the same controls). `out` is replaced either way.
bool rebuild(Item& root, std::vector<Node>& out);

// The same, saying which pane opened or closed and where focus belongs.
bool rebuild(Item& root, std::vector<Node>& out, Change& change);

// Lets the hosts' adjust reach the controls: installs the frame's handler for
// input::adjust() events (dil_input.h). A host built with accessibility calls
// it once as it starts; nothing else links the handler.
void enable_adjust();

// The handler's work, for a host or a test that holds a frame: `item` (a node's,
// checked to be in `root`'s tree now) takes focus, and is offered Plus for +1
// (Minus for -1; the control alone, for one whose arrows do not mean more --
// a Tumbler), then Up (Down), then -- not taken, as a horizontal slider leaves Up alone --
// Right (Left; swapped right to left, where a slider runs the other way). Only
// the control and what it holds hear them. Whether a key was taken. `dir` 0
// only gives it the focus.
bool adjust_item(const Ctx& c, Item& root, const void* item, int dir);

// The Android class name TalkBack expects for a role, e.g. "android.widget.Button".
// Exposed here (rather than only in the Java bridge) so the preview's
// inspector can show the same string a device would.
const char* android_class_name(AccessibleRole role);

// The role's own name, as Accessible.<Role> spells it in a .dil.
const char* role_name(AccessibleRole role);

} // namespace a11y
} // namespace dil
