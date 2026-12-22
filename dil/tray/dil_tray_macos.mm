// dil::tray on macOS: an NSStatusItem in the menu bar with an NSMenu. See
// dil_tray.h. Written without a Mac to try it on (as the other Cocoa parts of
// DIL's Linux/macOS desktop work were): check it before relying on it.
//
// A click on the item opens the menu, as macOS status items do; with no menu
// it is a Trigger. Messages go through NSUserNotification's successor only when
// the app is bundled; here show_message() answers false.

#include "dil/tray/dil_tray.h"

#import <Cocoa/Cocoa.h>

#include <algorithm>
#include <string>
#include <vector>

@interface DilTrayTarget : NSObject
- (void)clicked:(id)sender;
- (void)picked:(NSMenuItem*)item;
@end

namespace {

NSStatusItem*  g_item   = nil;
DilTrayTarget* g_target = nil;

// Never nil: bytes that are not UTF-8 make stringWithUTF8String: answer nil,
// and an NSMenuItem made with a nil title throws.
NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

NSImage* image_from(const dil::tray::detail::State& s)
{
    if (s.rgba.empty())
    {
        NSImage* app = [NSApp applicationIconImage];
        NSImage* copy = [app copy];
        [copy setSize:NSMakeSize(18, 18)];
        return copy;
    }
    NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                    pixelsWide:s.w
                                                                    pixelsHigh:s.h
                                                                 bitsPerSample:8
                                                               samplesPerPixel:4
                                                                      hasAlpha:YES
                                                                      isPlanar:NO
                                                                colorSpaceName:NSDeviceRGBColorSpace
                                                                  bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                                                                   bytesPerRow:s.w * 4
                                                                  bitsPerPixel:32];
    memcpy([rep bitmapData], s.rgba.data(), s.rgba.size());
    NSImage* img = [[NSImage alloc] initWithSize:NSMakeSize(18, 18)];
    [img addRepresentation:rep];
    return img;
}

// Nested only so deep, and an item whose id is already a submenu above it
// opens none, as on Windows and Linux: duplicate ids can make an item its own
// submenu (or a ring of them), which recursed until the stack ran out
// (review 2026-11-06b).
constexpr int kMaxMenuLevels = 16;

NSMenu* menu_for(const std::vector<dil::tray::MenuItem>& items, const std::string& parent, int level = 0,
                 std::vector<std::string>* above = nullptr)
{
    std::vector<std::string> root;
    if (!above)
        above = &root;
    NSMenu* m = [[NSMenu alloc] init];
    [m setAutoenablesItems:NO];
    for (size_t i = 0; i < items.size(); ++i)
    {
        const dil::tray::MenuItem& it = items[i];
        if (it.parent != parent)
            continue;
        if (it.separator)
        {
            [m addItem:[NSMenuItem separatorItem]];
            continue;
        }
        NSMenuItem* mi = [[NSMenuItem alloc] initWithTitle:ns(it.text) action:@selector(picked:) keyEquivalent:@""];
        [mi setTarget:g_target];
        [mi setTag:(NSInteger)(i + 1)];
        [mi setEnabled:it.enabled];
        if (it.checkable)
            [mi setState:it.checked ? NSControlStateValueOn : NSControlStateValueOff];
        bool children = false;
        if (level + 1 < kMaxMenuLevels && !it.id.empty() &&
            std::find(above->begin(), above->end(), it.id) == above->end())
            for (const auto& c : items)
                children = children || c.parent == it.id;
        if (children)
        {
            above->push_back(it.id);
            [mi setSubmenu:menu_for(items, it.id, level + 1, above)];
            above->pop_back();
        }
        [m addItem:mi];
    }
    return m;
}

} // namespace

@implementation DilTrayTarget
- (void)clicked:(id)sender
{
    (void)sender;
    dil::tray::detail::activated(dil::tray::Reason::Trigger);
}
- (void)picked:(NSMenuItem*)item
{
    const auto& m = dil::tray::detail::state().menu;
    const NSInteger i = [item tag];
    if (i >= 1 && i <= (NSInteger)m.size())
    {
        const std::string id = m[(size_t)i - 1].id;
        dil::tray::detail::triggered(id);
    }
}
@end

namespace dil {
namespace tray {
namespace detail {

bool backend_available() { return true; }

void backend_update(const State& s)
{
    if (!s.visible)
    {
        if (g_item)
        {
            [[NSStatusBar systemStatusBar] removeStatusItem:g_item];
            g_item = nil;
        }
        return;
    }
    if (!g_target)
        g_target = [[DilTrayTarget alloc] init];
    if (!g_item)
        g_item = [[NSStatusBar systemStatusBar] statusItemWithLength:NSSquareStatusItemLength];
    NSStatusBarButton* b = [g_item button];
    [b setImage:image_from(s)];
    std::string tip = s.title.empty() ? s.tooltip : (s.tooltip.empty() ? s.title : s.title + "\n" + s.tooltip);
    [b setToolTip:ns(tip)];
    if (s.menu.empty())
    {
        [g_item setMenu:nil];
        [b setTarget:g_target];
        [b setAction:@selector(clicked:)];
    }
    else
        [g_item setMenu:menu_for(s.menu, std::string())];
}

bool backend_message(const std::string&, const std::string&, int) { return false; }

} // namespace detail
} // namespace tray
} // namespace dil
