// NSAccessibility over dil::a11y: see dil_a11y_cocoa.h.

#include "dil/support/macos/dil_a11y_cocoa.h"

// Only for an app with ACCESSIBILITY; the header has the no-ops otherwise.
#if DIL_ACCESSIBILITY

#import <AppKit/AppKit.h>

#include "dil/runtime/dil_input.h"

#include <string>

namespace dil {
namespace desktop {
namespace mac {
namespace ax {
namespace {

std::vector<a11y::Node> g_nodes;
std::vector<Vec2>       g_taps;
bool                    g_asked = false;
int                     g_focus = -1;
__weak NSView*          g_view  = nil;
NSMutableArray*         g_elements = nil;   // one per node, reused while the node count stays

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

} // namespace

const char* mac_role(AccessibleRole role)
{
    switch (role)
    {
    case AccessibleRole::Button:       return "AXButton";
    case AccessibleRole::CheckBox:     return "AXCheckBox";
    case AccessibleRole::RadioButton:  return "AXRadioButton";
    case AccessibleRole::Switch:       return "AXCheckBox";      // NSSwitch reports a check box with a subrole
    case AccessibleRole::StaticText:   return "AXStaticText";
    case AccessibleRole::EditableText: return "AXTextField";
    case AccessibleRole::Image:        return "AXImage";
    case AccessibleRole::Slider:       return "AXSlider";
    case AccessibleRole::ProgressBar:  return "AXProgressIndicator";
    case AccessibleRole::ComboBox:     return "AXPopUpButton";
    case AccessibleRole::Link:         return "AXLink";
    case AccessibleRole::Header:       return "AXHeading";
    case AccessibleRole::ListItem:     return "AXCell";
    case AccessibleRole::AlertMessage: return "AXStaticText";
    case AccessibleRole::PageTab:      return "AXRadioButton";   // a tab is a radio button there (subrole AXTabButton)
    case AccessibleRole::MenuItem:     return "AXMenuItem";
    case AccessibleRole::Dialog:       return "AXGroup";
    case AccessibleRole::List:         return "AXList";
    case AccessibleRole::None:         break;
    }
    return "AXGroup";
}

} // namespace ax
} // namespace mac
} // namespace desktop
} // namespace dil

namespace ax = dil::desktop::mac::ax;

@interface DilAXElement : NSAccessibilityElement
@property(nonatomic) int index;
@end

@implementation DilAXElement

- (const dil::a11y::Node*)node
{
    return self.index >= 0 && self.index < (int)ax::g_nodes.size() ? &ax::g_nodes[(size_t)self.index] : nullptr;
}

- (NSAccessibilityRole)accessibilityRole
{
    const dil::a11y::Node* n = [self node];
    return n ? [NSString stringWithUTF8String:ax::mac_role(n->role)] : NSAccessibilityUnknownRole;
}

- (NSAccessibilitySubrole)accessibilitySubrole
{
    const dil::a11y::Node* n = [self node];
    if (n && n->role == dil::AccessibleRole::PageTab)
        return NSAccessibilityTabButtonSubrole;
    return n && n->role == dil::AccessibleRole::Switch ? NSAccessibilitySwitchSubrole : nil;
}

- (NSString*)accessibilityLabel { const dil::a11y::Node* n = [self node]; return n ? ax::ns(n->name) : @""; }
- (NSString*)accessibilityHelp
{
    const dil::a11y::Node* n = [self node];
    return n && !n->description.empty() ? ax::ns(n->description) : nil;
}
- (BOOL)isAccessibilityEnabled { const dil::a11y::Node* n = [self node]; return n ? n->enabled : NO; }
- (BOOL)isAccessibilityFocused { const dil::a11y::Node* n = [self node]; return n ? n->focused : NO; }
- (BOOL)isAccessibilityElement { return YES; }

- (id)accessibilityValue
{
    const dil::a11y::Node* n = [self node];
    if (!n)
        return nil;
    if (n->checkable)
        return @(n->checked ? 1 : 0);
    if (n->role == dil::AccessibleRole::StaticText)
        return ax::ns(n->name);
    // A slider's value, as VoiceOver says it after each step.
    if (n->adjustable)
        return ax::ns(n->description);
    return nil;
}

// Pixels of the view, top-left first -> the screen, in points, bottom-left first (Cocoa's).
- (NSRect)accessibilityFrame
{
    const dil::a11y::Node* n = [self node];
    NSView* v = ax::g_view;
    if (!n || !v || !v.window)
        return NSZeroRect;
    const CGFloat s = v.window.backingScaleFactor > 0 ? v.window.backingScaleFactor : 1.0;
    NSRect r = NSMakeRect(n->bounds.x / s, n->bounds.y / s, n->bounds.w / s, n->bounds.h / s);
    r = [v convertRect:r toView:nil];
    return [v.window convertRectToScreen:r];
}

- (id)accessibilityParent
{
    const dil::a11y::Node* n = [self node];
    if (n && n->parent >= 0 && n->parent < (int)ax::g_elements.count)
        return ax::g_elements[(NSUInteger)n->parent];
    return ax::g_view;
}

- (NSArray*)accessibilityChildren
{
    const dil::a11y::Node* n = [self node];
    NSMutableArray* out = [NSMutableArray array];
    if (n)
        for (int c : n->children)
            if (c >= 0 && c < (int)ax::g_elements.count)
                [out addObject:ax::g_elements[(NSUInteger)c]];
    return out;
}

// VO-Space, or a client's AXPress: a tap at the node's centre, on the next frame.
- (BOOL)accessibilityPerformPress
{
    const dil::a11y::Node* n = [self node];
    if (!n || !n->enabled)
        return NO;
    ax::g_taps.push_back(dil::Vec2(n->bounds.x + n->bounds.w * 0.5f, n->bounds.y + n->bounds.h * 0.5f));
    if (NSView* v = ax::g_view)
        v.needsDisplay = YES;
    return YES;
}

// VO-Shift-Up and Down (AXIncrement, AXDecrement) on a slider: the arrow keys
// the control already takes, on the next frame (dil::a11y::adjust_item).
- (void)accessibilityPerformIncrement
{
    const dil::a11y::Node* n = [self node];
    if (!n || !n->enabled || !n->adjustable)
        return;
    dil::input::adjust(n->item, 1, 0.0);
    if (NSView* v = ax::g_view)
        v.needsDisplay = YES;
}

- (void)accessibilityPerformDecrement
{
    const dil::a11y::Node* n = [self node];
    if (!n || !n->enabled || !n->adjustable)
        return;
    dil::input::adjust(n->item, -1, 0.0);
    if (NSView* v = ax::g_view)
        v.needsDisplay = YES;
}

- (BOOL)isAccessibilitySelectorAllowed:(SEL)sel
{
    if (sel == @selector(accessibilityPerformPress))
    {
        const dil::a11y::Node* n = [self node];
        return n && (n->clickable || n->checkable);
    }
    if (sel == @selector(accessibilityPerformIncrement) || sel == @selector(accessibilityPerformDecrement))
    {
        const dil::a11y::Node* n = [self node];
        return n && n->adjustable;
    }
    return [super isAccessibilitySelectorAllowed:sel];
}

@end

namespace dil {
namespace desktop {
namespace mac {
namespace ax {

namespace {

void sync_elements()
{
    if (!g_elements)
        g_elements = [NSMutableArray array];
    while (g_elements.count < g_nodes.size())
    {
        DilAXElement* e = [[DilAXElement alloc] init];
        e.index = (int)g_elements.count;
        [g_elements addObject:e];
    }
    while (g_elements.count > g_nodes.size())
        [g_elements removeLastObject];
}

} // namespace

void attach(void* ns_view)
{
    g_view = (__bridge NSView*)ns_view;
    a11y::enable_adjust();   // VoiceOver's increment and decrement reach the sliders
}

bool active() { return g_asked; }
int  node_count() { return (int)g_nodes.size(); }

std::vector<Vec2> take_taps()
{
    std::vector<Vec2> out;
    out.swap(g_taps);
    return out;
}

void* children()
{
    g_asked = true;
    sync_elements();
    NSMutableArray* top = [NSMutableArray array];
    for (size_t i = 0; i < g_nodes.size(); ++i)
        if (g_nodes[i].parent < 0)
            [top addObject:g_elements[i]];
    return (__bridge void*)top;
}

void* hit(double x, double y)
{
    g_asked = true;
    sync_elements();
    // The deepest node whose frame holds the point: later nodes are deeper or drawn above.
    for (size_t i = g_nodes.size(); i-- > 0;)
    {
        DilAXElement* e = g_elements[i];
        if (NSPointInRect(NSMakePoint(x, y), e.accessibilityFrame))
            return (__bridge void*)e;
    }
    return nullptr;
}

void* focused()
{
    g_asked = true;
    sync_elements();
    return g_focus >= 0 && g_focus < (int)g_elements.count ? (__bridge void*)g_elements[(NSUInteger)g_focus] : nullptr;
}

void update(Item& root)
{
    // Accessible.name and .description, worked out once a client has asked
    // (dil::a11y::names_wanted()): the next frame has them all.
    const bool asked = g_asked || NSWorkspace.sharedWorkspace.isVoiceOverEnabled;
    if (asked != a11y::names_wanted())
    {
        a11y::set_names_wanted(asked);
        if (asked)
            want_next_frame();
    }
    if (!asked)
        return;
    g_asked = true;
    std::vector<a11y::Node> old = g_nodes;
    a11y::Change change;   // a popup, menu or drawer opened or closed
    const bool changed = a11y::rebuild(root, g_nodes, change);
    int focus = -1;
    for (size_t i = 0; i < g_nodes.size(); ++i)
        if (g_nodes[i].focused)
            focus = (int)i;
    // A pane that opened takes VoiceOver's focus unless the keyboard's is in it;
    // one that closed hands it back to its opener.
    if (change.focus >= 0 &&
        (change.closed || focus < 0 || g_nodes[(size_t)focus].layer != g_nodes[(size_t)change.focus].layer))
        focus = change.focus;
    sync_elements();
    NSView* v = g_view;
    if (!v)
        return;
    if (changed)
    {
        bool structure = old.size() != g_nodes.size();
        for (size_t i = 0; i < g_nodes.size() && !structure; ++i)
        {
            const a11y::Node &a = g_nodes[i], &b = old[i];
            if (a.parent != b.parent || a.role != b.role || a.children != b.children)
                structure = true;
            else if (a.checkable && a.checked != b.checked)
                NSAccessibilityPostNotification(g_elements[i], NSAccessibilityValueChangedNotification);
            else if (a.name != b.name)
                NSAccessibilityPostNotification(g_elements[i], NSAccessibilityTitleChangedNotification);
        }
        if (structure)
            NSAccessibilityPostNotification(v, NSAccessibilityLayoutChangedNotification);
        // An AlertMessage that appeared or changed (a toast): VoiceOver says
        // it where it is.
        if (!change.announce.empty())
            NSAccessibilityPostNotificationWithUserInfo(
                NSApp, NSAccessibilityAnnouncementRequestedNotification,
                @{ NSAccessibilityAnnouncementKey: [NSString stringWithUTF8String:change.announce.c_str()],
                   NSAccessibilityPriorityKey: @(NSAccessibilityPriorityHigh) });
    }
    if (focus >= 0 && focus != g_focus)
        NSAccessibilityPostNotification(g_elements[(NSUInteger)focus], NSAccessibilityFocusedUIElementChangedNotification);
    g_focus = focus;
}

} // namespace ax
} // namespace mac
} // namespace desktop
} // namespace dil

#endif // DIL_ACCESSIBILITY
