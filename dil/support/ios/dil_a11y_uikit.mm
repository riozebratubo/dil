// UIAccessibility over dil::a11y: see dil_a11y_uikit.h.

#include "dil/support/ios/dil_a11y_uikit.h"

// Only for an app with ACCESSIBILITY; the header has the no-ops otherwise.
#if DIL_ACCESSIBILITY

#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/support/dil_desktop_host.h"
#include "dil/support/ios/dil_view_uikit.h"

#import <UIKit/UIKit.h>

#include <string>

namespace dil {
namespace desktop {
namespace ios {
namespace a11y {
namespace {

std::vector<dil::a11y::Node> g_nodes;
std::vector<Vec2>            g_taps;
bool                         g_asked = false;
int                          g_focus = -1;
__weak UIView*               g_view  = nil;
NSMutableArray*              g_elements = nil;   // one per node, reused while the node count stays

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

} // namespace

unsigned long traits_of(AccessibleRole role)
{
    switch (role)
    {
    case AccessibleRole::Button:       return UIAccessibilityTraitButton;
    case AccessibleRole::CheckBox:
    case AccessibleRole::RadioButton:  return UIAccessibilityTraitButton;
    case AccessibleRole::Switch:
        if (@available(iOS 17.0, *))
            return UIAccessibilityTraitToggleButton;
        return UIAccessibilityTraitButton;
    case AccessibleRole::StaticText:   return UIAccessibilityTraitStaticText;
    case AccessibleRole::EditableText: return UIAccessibilityTraitNone;
    case AccessibleRole::Image:        return UIAccessibilityTraitImage;
    case AccessibleRole::Slider:       return UIAccessibilityTraitNone;
    case AccessibleRole::ProgressBar:  return UIAccessibilityTraitUpdatesFrequently;
    case AccessibleRole::ComboBox:     return UIAccessibilityTraitButton;
    case AccessibleRole::PageTab:
    case AccessibleRole::MenuItem:     return UIAccessibilityTraitButton;
    case AccessibleRole::Link:         return UIAccessibilityTraitLink;
    case AccessibleRole::Header:       return UIAccessibilityTraitHeader;
    case AccessibleRole::AlertMessage: return UIAccessibilityTraitStaticText;
    case AccessibleRole::ListItem:
    case AccessibleRole::Dialog:
    case AccessibleRole::List:
    case AccessibleRole::None:         break;
    }
    return UIAccessibilityTraitNone;
}

} // namespace a11y
} // namespace ios
} // namespace desktop
} // namespace dil

namespace ax = dil::desktop::ios::a11y;

@interface DilAXElement : UIAccessibilityElement
@property(nonatomic) int index;
@end

@implementation DilAXElement

- (const dil::a11y::Node*)node
{
    return self.index >= 0 && self.index < (int)ax::g_nodes.size() ? &ax::g_nodes[(size_t)self.index] : nullptr;
}

- (BOOL)isAccessibilityElement { return YES; }

- (NSString*)accessibilityLabel { const dil::a11y::Node* n = [self node]; return n ? ax::ns(n->name) : @""; }

- (NSString*)accessibilityHint
{
    const dil::a11y::Node* n = [self node];
    return n && !n->description.empty() ? ax::ns(n->description) : nil;
}

- (UIAccessibilityTraits)accessibilityTraits
{
    const dil::a11y::Node* n = [self node];
    if (!n)
        return UIAccessibilityTraitNone;
    UIAccessibilityTraits t = (UIAccessibilityTraits)ax::traits_of(n->role);
    if (!n->enabled)
        t |= UIAccessibilityTraitNotEnabled;
    if (n->checkable && n->checked)
        t |= UIAccessibilityTraitSelected;
    // A slider: VoiceOver's swipe up or down steps it (accessibilityIncrement).
    if (n->adjustable)
        t |= UIAccessibilityTraitAdjustable;
    return t;
}

- (NSString*)accessibilityValue
{
    const dil::a11y::Node* n = [self node];
    if (!n)
        return nil;
    if (n->checkable)
        return n->checked ? @"1" : @"0";
    // An adjustable element's value is what VoiceOver says after each step.
    if (n->adjustable && !n->description.empty())
        return ax::ns(n->description);
    return nil;
}

// VoiceOver's swipe up and down on an adjustable element: the arrow keys the
// control already takes, on the next frame (dil::a11y::adjust_item).
- (void)accessibilityIncrement
{
    const dil::a11y::Node* n = [self node];
    if (!n || !n->enabled || !n->adjustable)
        return;
    dil::input::adjust(n->item, 1, 0.0);
    dil::desktop::ios::loop::request();
}

- (void)accessibilityDecrement
{
    const dil::a11y::Node* n = [self node];
    if (!n || !n->enabled || !n->adjustable)
        return;
    dil::input::adjust(n->item, -1, 0.0);
    dil::desktop::ios::loop::request();
}

// The node's pixels (the view's, top-left first) -> the screen, in points.
- (CGRect)accessibilityFrame
{
    const dil::a11y::Node* n = [self node];
    UIView* v = ax::g_view;
    if (!n || !v || !v.window)
        return CGRectZero;
    UIScreen* sc = v.window.screen ?: UIScreen.mainScreen;
    const CGFloat s = sc.nativeScale > 0 ? sc.nativeScale : 1.0;
    const CGRect r = CGRectMake(n->bounds.x / s, n->bounds.y / s, n->bounds.w / s, n->bounds.h / s);
    return UIAccessibilityConvertFrameToScreenCoordinates(r, v);
}

// A double tap under VoiceOver (or Switch Control's select): a tap at the node's centre, on the next frame.
- (BOOL)accessibilityActivate
{
    const dil::a11y::Node* n = [self node];
    if (!n || !n->enabled || !(n->clickable || n->checkable))
        return NO;
    ax::g_taps.push_back(dil::Vec2(n->bounds.x + n->bounds.w * 0.5f, n->bounds.y + n->bounds.h * 0.5f));
    dil::desktop::ios::loop::request();
    return YES;
}

@end

namespace dil {
namespace desktop {
namespace ios {
namespace a11y {
namespace {

void sync_elements()
{
    if (!g_elements)
        g_elements = [NSMutableArray array];
    while (g_elements.count < g_nodes.size())
    {
        DilAXElement* e = [[DilAXElement alloc] initWithAccessibilityContainer:g_view];
        e.index = (int)g_elements.count;
        [g_elements addObject:e];
    }
    while (g_elements.count > g_nodes.size())
        [g_elements removeLastObject];
}

} // namespace

void attach(void* ui_view)
{
    g_view = (__bridge UIView*)ui_view;
    dil::a11y::enable_adjust();   // VoiceOver's increment and decrement reach the sliders
}

bool active() { return g_asked; }
int  node_count() { return (int)g_nodes.size(); }

std::vector<Vec2> take_taps()
{
    std::vector<Vec2> out;
    out.swap(g_taps);
    return out;
}

void* elements()
{
    g_asked = true;
    sync_elements();
    // Only what says something: a node with a name, or one a tap does something to.
    NSMutableArray* out = [NSMutableArray array];
    for (size_t i = 0; i < g_nodes.size(); ++i)
        if (!g_nodes[i].name.empty() || g_nodes[i].clickable || g_nodes[i].checkable || g_nodes[i].adjustable)
            [out addObject:g_elements[i]];
    return (__bridge_retained void*)out;
}

// The two-finger Z: Back, as the edge swipe is.
bool escape()
{
    const double now = now_seconds();
    host::deliver_back_button(true, now);
    host::deliver_back_button(false, now);
    loop::request();
    return true;
}

// The three-finger scroll: a few notches of the wheel at the middle of the view.
bool scroll(int direction)
{
    UIView* v = g_view;
    if (!v)
        return false;
    UIScreen* sc = v.window.screen ?: UIScreen.mainScreen;
    const float s = (float)(sc.nativeScale > 0 ? sc.nativeScale : 1.0);
    const float x = (float)v.bounds.size.width * 0.5f * s, y = (float)v.bounds.size.height * 0.5f * s;
    float dx = 0, dy = 0;
    switch (direction)
    {
    case UIAccessibilityScrollDirectionUp:   dy = -3; break;   // the content moves up: the wheel turns toward the user
    case UIAccessibilityScrollDirectionDown: dy = 3; break;
    case UIAccessibilityScrollDirectionLeft: dx = -3; break;
    case UIAccessibilityScrollDirectionRight: dx = 3; break;
    default: return false;
    }
    dil::input::wheel(x, y, dx, dy, now_seconds());
    loop::request();
    return true;
}

void update(Item& root)
{
    // Accessible.name and .description, worked out once VoiceOver, Switch
    // Control or an inspector has asked (dil::a11y::names_wanted()): the next
    // frame has them all.
    const bool asked = g_asked || UIAccessibilityIsVoiceOverRunning() || UIAccessibilityIsSwitchControlRunning();
    if (asked != ::dil::a11y::names_wanted())
    {
        ::dil::a11y::set_names_wanted(asked);
        if (asked)
            want_next_frame();
    }
    if (!asked)
        return;
    g_asked = true;
    std::vector<dil::a11y::Node> old = g_nodes;
    dil::a11y::Change change;   // a popup, menu or drawer opened or closed
    const bool changed = dil::a11y::rebuild(root, g_nodes, change);
    int focus = -1;
    for (size_t i = 0; i < g_nodes.size(); ++i)
        if (g_nodes[i].focused)
            focus = (int)i;
    sync_elements();
    if (!g_view)
        return;
    if (changed)
    {
        bool structure = old.size() != g_nodes.size();
        for (size_t i = 0; i < g_nodes.size() && !structure; ++i)
        {
            const dil::a11y::Node &a = g_nodes[i], &b = old[i];
            if (a.parent != b.parent || a.role != b.role || a.children != b.children || a.name != b.name ||
                (a.checkable && a.checked != b.checked))
                structure = true;
        }
        // A pane: the screen changed, and VoiceOver lands on its first element,
        // or back on what opened it.
        if ((change.opened || change.closed) && change.focus >= 0 && (size_t)change.focus < g_elements.count)
            UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,
                                            g_elements[(NSUInteger)change.focus]);
        else if (structure)
            UIAccessibilityPostNotification(UIAccessibilityLayoutChangedNotification, nil);
        // An AlertMessage that appeared or changed (a toast): said where
        // VoiceOver is, which stays put.
        if (!change.announce.empty())
            UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification,
                                            [NSString stringWithUTF8String:change.announce.c_str()]);
    }
    if (focus >= 0 && focus != g_focus && (size_t)focus < g_elements.count)
        UIAccessibilityPostNotification(UIAccessibilityLayoutChangedNotification, g_elements[(NSUInteger)focus]);
    g_focus = focus;
}

} // namespace a11y
} // namespace ios
} // namespace desktop
} // namespace dil

#endif // DIL_ACCESSIBILITY
