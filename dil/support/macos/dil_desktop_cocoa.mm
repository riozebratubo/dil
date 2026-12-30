// The Mac desktop layer: see dil_desktop_cocoa.h.
//
// Objective-C++ with ARC, still -fno-exceptions -fno-rtti: nothing here throws or catches.

#include "dil/support/macos/dil_desktop_cocoa.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/runtime/dil_case.h"
#include "dil/support/dil_desktop.h"
#include "dil/support/macos/dil_a11y_cocoa.h"

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>   // kVK_* key codes
#import <CoreVideo/CoreVideo.h>
#import <IOKit/pwr_mgt/IOPMLib.h>
#import <QuartzCore/QuartzCore.h>
#import <Metal/Metal.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <dlfcn.h>
#include <math.h>

#include <algorithm>
#include <atomic>

// OpenGL is deprecated on macOS and still shipped (26.5 has 4.1 core). It is the bring-up path and the
// fallback (decision 7); its warnings are silenced in this one file.
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

#define LOGI(...) dil::log_info("dil", __VA_ARGS__)
#define LOGE(...) dil::log_error("dil", __VA_ARGS__)

namespace dil {
namespace desktop {
namespace mac {
namespace {

using dil::keys::from_host;

class CocoaDisplay;
class CocoaChild;
// A docked bar that AppKit moved put back where its dock put it (CocoaChild::keep_docked).
void keep_bar_docked(NSWindow* w);
// Whether every popup up belongs to a bar (or to a popup of one).
bool only_bar_popups();
NSRect bars_off(NSScreen* s, NSRect visible);
CocoaDisplay* g_display = nullptr;
__weak NSWindow* g_main_window = nil;
AppCallbacks  g_cb;

// What a view of ours feeds: the window it reports into, and how it draws.
struct ViewState
{
    Window*     win = nullptr;
    bool        main = false;
    bool        popup = false;
    bool        passive = false;   // a tooltip: every press goes through
    float       pad = 0.0f;        // a popup's see-through room, pixels
    dil::Rect   content{};         // a popup's content inside its window, pixels (from pad and the frame)
    Surface     surface = Surface::GL;
    NSOpenGLContext* gl = nil;
    bool             gl_resized = false;   // the surface follows the view's size at the next frame (gl_begin)
    CAMetalLayer*    metal = nil;
};

std::u32string u32_of(NSString* s)
{
    std::u32string out;
    if (!s)
        return out;
    NSData* d = [s dataUsingEncoding:NSUTF32LittleEndianStringEncoding];
    const char32_t* p = (const char32_t*)d.bytes;
    out.assign(p, p + d.length / 4);
    return out;
}

std::string utf8(NSString* s) { return s ? std::string(s.UTF8String ? s.UTF8String : "") : std::string(); }

// Where code point `cp` of `s` (UTF-8) is in UTF-16 units, which is what an
// NSRange counts: a TextInput's positions are code points, and past an emoji
// (two units) the input method was told a place one too early (review 2026-11-04e).
NSUInteger u16_at(const std::string& s, int cp)
{
    NSUInteger u = 0;
    size_t     i = 0;
    while (cp > 0 && i < s.size())
    {
        const unsigned char c   = (unsigned char)s[i];
        const size_t        len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        u += len == 4 ? 2 : 1;
        i += len;
        --cp;
    }
    return u;
}
NSString*   ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

void dirty_all();
void note_position(Window* win, NSWindow* w);
void keep_owned_above(NSWindow* owner);

} // namespace
} // namespace mac
} // namespace desktop
} // namespace dil

namespace mac = dil::desktop::mac;
namespace dhost = dil::desktop::host;

//=============================================================================
// Keys
//=============================================================================

int mac::dil_mods_from_mac(unsigned long flags)
{
    using namespace dil::keys;
    int m = 0;
    if (flags & NSEventModifierFlagShift)      m |= ShiftModifier;
    if (flags & NSEventModifierFlagControl)    m |= ControlModifier;   // physical: from_host() makes it Meta
    if (flags & NSEventModifierFlagOption)     m |= AltModifier;
    if (flags & NSEventModifierFlagCommand)    m |= MetaModifier;      // physical: from_host() makes it Control
    return m;
}

int mac::dil_key_from_mac(unsigned short code, const std::u32string& chars, bool& keypad)
{
    using namespace dil::keys;
    keypad = false;
    switch (code)
    {
    case kVK_Return:          return Key_Return;
    case kVK_ANSI_KeypadEnter: keypad = true; return Key_Enter;
    case kVK_Tab:             return Key_Tab;
    case kVK_Space:           return Key_Space;
    case kVK_Delete:          return Key_Backspace;
    case kVK_ForwardDelete:   return Key_Delete;
    case kVK_Escape:          return Key_Escape;
    case kVK_Command:
    case kVK_RightCommand:    return Key_Meta;      // physical (from_host swaps them)
    case kVK_Shift:
    case kVK_RightShift:      return Key_Shift;
    case kVK_CapsLock:        return Key_CapsLock;
    case kVK_Option:
    case kVK_RightOption:     return Key_Alt;
    case kVK_Control:
    case kVK_RightControl:    return Key_Control;
    case kVK_Function:        return 0;
    case kVK_F1:  return Key_F1;      case kVK_F2:  return Key_F2;      case kVK_F3:  return Key_F3;
    case kVK_F4:  return Key_F4;      case kVK_F5:  return Key_F5;      case kVK_F6:  return Key_F6;
    case kVK_F7:  return Key_F7;      case kVK_F8:  return Key_F8;      case kVK_F9:  return Key_F9;
    case kVK_F10: return Key_F10;     case kVK_F11: return Key_F11;     case kVK_F12: return Key_F12;
    case kVK_F13: return Key_F1 + 12; case kVK_F14: return Key_F1 + 13; case kVK_F15: return Key_F1 + 14;
    case kVK_F16: return Key_F1 + 15; case kVK_F17: return Key_F1 + 16; case kVK_F18: return Key_F1 + 17;
    case kVK_F19: return Key_F1 + 18; case kVK_F20: return Key_F1 + 19;
    case kVK_Help:            return Key_Insert;    // where Insert is on a PC keyboard
    case kVK_Home:            return Key_Home;
    case kVK_End:             return Key_End;
    case kVK_PageUp:          return Key_PageUp;
    case kVK_PageDown:        return Key_PageDown;
    case kVK_LeftArrow:       return Key_Left;
    case kVK_RightArrow:      return Key_Right;
    case kVK_UpArrow:         return Key_Up;
    case kVK_DownArrow:       return Key_Down;
    case kVK_VolumeUp:        return Key_VolumeUp;
    case kVK_VolumeDown:      return Key_VolumeDown;
    case kVK_Mute:            return Key_VolumeMute;
    case kVK_ANSI_Keypad0: case kVK_ANSI_Keypad1: case kVK_ANSI_Keypad2: case kVK_ANSI_Keypad3:
    case kVK_ANSI_Keypad4: case kVK_ANSI_Keypad5: case kVK_ANSI_Keypad6: case kVK_ANSI_Keypad7:
    case kVK_ANSI_Keypad8: case kVK_ANSI_Keypad9:
    case kVK_ANSI_KeypadDecimal: case kVK_ANSI_KeypadMultiply: case kVK_ANSI_KeypadPlus:
    case kVK_ANSI_KeypadDivide: case kVK_ANSI_KeypadMinus: case kVK_ANSI_KeypadEquals:
    case kVK_ANSI_KeypadClear:
        keypad = true;
        break;
    default:
        break;
    }
    // Everything else is named by what it types with no modifier: the layout's own letter
    // (an AZERTY 'A' is Key_A), upper-cased.
    if (chars.size() != 1)
        return 0;
    char32_t c = chars[0];
    if (c >= 0xF700 && c <= 0xF8FF)   // the function keys' private-use characters, handled above
        return 0;
    if (c < 0x20 || c == 0x7f)
        return 0;
    // A letter key is named by its upper case: 'a' -> Key_A, but also e-acute, Cyrillic, Greek.
    return (int)dil::ucase::to_upper((uint32_t)c);
}

//=============================================================================
// The loop
//=============================================================================

namespace dil {
namespace desktop {
namespace mac {
namespace {

void (*g_frame)()          = nullptr;
CFRunLoopSourceRef g_wake  = nullptr;
CFRunLoopObserverRef g_obs = nullptr;
CFRunLoopTimerRef g_timer  = nullptr;
double            g_timer_at = dil::kNever;
bool              g_running  = false;
bool              g_in_frame = false;
bool              g_resize_frame = false;   // drawing for a step of a live resize: no wait for the display's tick

CVDisplayLinkRef        g_link = nullptr;
std::atomic<bool>       g_link_on{ false };
std::atomic<uint64_t>   g_ticks{ 0 };
int                     g_idle_ticks = 0;

void run_frame()
{
    if (!g_frame || g_in_frame)
        return;
    g_in_frame = true;
    g_frame();
    g_in_frame = false;
}

// A step of a live resize, drawn before AppKit commits the window's new size: left to the loop, the window was
// shown at the new size with the last frame stretched over it until the next one (2026-12-27).
void resize_frame()
{
    g_resize_frame = true;
    run_frame();
    g_resize_frame = false;
}

void observer_cb(CFRunLoopObserverRef, CFRunLoopActivity, void*) { run_frame(); }
void wake_perform(void*) {}
void timer_cb(CFRunLoopTimerRef, void*) { g_timer_at = dil::kNever; }

CVReturn link_cb(CVDisplayLinkRef, const CVTimeStamp*, const CVTimeStamp*, CVOptionFlags, CVOptionFlags*, void*)
{
    g_ticks.fetch_add(1, std::memory_order_relaxed);
    loop::request();
    return kCVReturnSuccess;
}

} // namespace

namespace loop {

void run(void (*frame)())
{
    g_frame = frame;
    CFRunLoopRef rl = CFRunLoopGetMain();
    if (!g_wake)
    {
        CFRunLoopSourceContext ctx{};
        ctx.perform = &wake_perform;
        g_wake = CFRunLoopSourceCreate(nullptr, 0, &ctx);
        CFRunLoopAddSource(rl, g_wake, kCFRunLoopCommonModes);
        // Before every wait -- in the default mode, in live resize and in a modal panel's loop alike -- the host
        // is asked whether a frame is due.
        g_obs = CFRunLoopObserverCreate(nullptr, kCFRunLoopBeforeWaiting, true, 0, &observer_cb, nullptr);
        CFRunLoopAddObserver(rl, g_obs, kCFRunLoopCommonModes);
    }
    g_running = true;
    // A frame before the first wait: the window's first picture.
    request();
    [NSApp run];
    g_running = false;
}

void stop()
{
    if (!g_running)
        return;
    [NSApp stop:nil];
    // stop: takes effect after the next event: post one so run returns now.
    NSEvent* e = [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0
                                   timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0];
    [NSApp postEvent:e atStart:YES];
}

void request()
{
    if (g_wake)
    {
        CFRunLoopSourceSignal(g_wake);
        CFRunLoopWakeUp(CFRunLoopGetMain());
    }
}

void wake_at(double t)
{
    if (t == g_timer_at)
        return;
    if (g_timer)
    {
        CFRunLoopTimerInvalidate(g_timer);
        CFRelease(g_timer);
        g_timer = nullptr;
    }
    g_timer_at = t;
    if (t >= dil::kNever)
        return;
    const double in = std::max(0.0, t - now_seconds());
    g_timer = CFRunLoopTimerCreate(nullptr, CFAbsoluteTimeGetCurrent() + in, 0, 0, 0, &timer_cb, nullptr);
    CFRunLoopAddTimer(CFRunLoopGetMain(), g_timer, kCFRunLoopCommonModes);
}

void animate(bool on)
{
    if (on)
    {
        g_idle_ticks = 0;
        if (g_link_on.load())
            return;
        if (!g_link)
        {
            if (CVDisplayLinkCreateWithActiveCGDisplays(&g_link) != kCVReturnSuccess)
            {
                g_link = nullptr;
                return;
            }
            CVDisplayLinkSetOutputCallback(g_link, &link_cb, nullptr);
        }
        // The display the main window is on, so the ticks are its refresh.
        if (NSWindow* w = g_main_window)
            if (NSNumber* n = w.screen.deviceDescription[@"NSScreenNumber"])
                CVDisplayLinkSetCurrentCGDisplay(g_link, (CGDirectDisplayID)n.unsignedIntValue);
        CVDisplayLinkStart(g_link);
        g_link_on = true;
        return;
    }
    // Off once a few ticks went by with nothing to animate: starting and stopping every frame costs more. Ticks, not
    // calls: a burst of input runs the loop many times within one refresh.
    static uint64_t seen = 0;
    const uint64_t  now  = g_ticks.load(std::memory_order_relaxed);
    if (now == seen)
        return;
    seen = now;
    if (g_link_on.load() && ++g_idle_ticks > 30)
    {
        CVDisplayLinkStop(g_link);
        g_link_on = false;
    }
}

uint64_t ticks() { return g_ticks.load(std::memory_order_relaxed); }

} // namespace loop
} // namespace mac
} // namespace desktop
} // namespace dil

//=============================================================================
// The view
//=============================================================================

@interface DilView : NSView <NSTextInputClient, NSDraggingSource>
{
@public
    mac::ViewState st;
    NSTrackingArea* tracking;
    // A left press with Control held is the Mac's right click (one-button
    // mice, trackpads): pressed so, its release is the right button's too.
    BOOL ctrlRight;
    NSMutableAttributedString* marked;
    BOOL in_key_down;
    BOOL key_used;          // interpretKeyEvents: did something with the key
    // A trackpad pinch or rotation, as two touch points round where it started.
    BOOL  gesturing;
    float g_cx, g_cy, g_span, g_angle;
    // Swipe-back's accumulated horizontal travel.
}
@end

namespace dil {
namespace desktop {
namespace mac {
namespace {

// The editor the input method speaks for (an ImeHooks show without a hide), and the view it is in.
dil::TextInput* g_ime_target = nullptr;

void notify_dirty(Window* w)
{
    if (w)
        w->wants_frame = true;
    loop::request();
}

// A frame's GL begins here: the context current and, when the view's size changed, its surface made to follow.
// Not from the resize itself (setFrameSize): Apple's software renderer (a VM with no GPU) still holds the old
// surface for what it has queued, and then copies frames into the wrong one -- a scrambled picture for good while
// the frames themselves are right -- or draws into one already freed (a crash in gldRenderFillPolygon). So all
// it has queued is finished first. While the user drags the surface is only told; after, it is made afresh, as
// `update` alone does not mend one gone wrong.
void gl_begin(DilView* v)
{
    NSOpenGLContext* gl = v->st.gl;
    if (!gl)
        return;
    [gl makeCurrentContext];
    if (!v->st.gl_resized)
        return;
    v->st.gl_resized = false;
    // The surface keeps nothing through this: a Window's frame is drawn even if nothing in it changed.
    if (v->st.win)
        v->st.win->uncovered = true;
    static void (*finish)() = (void (*)())dlsym(RTLD_DEFAULT, "glFinish");
    if (finish)
        finish();
    if (v.inLiveResize)
    {
        [gl update];
        return;
    }
    [gl clearDrawable];
    gl.view = v;
    [gl update];
    [gl makeCurrentContext];
}

void update_size(DilView* v)
{
    Window* w = v->st.win;
    if (!w)
        return;
    const NSRect b  = v.bounds;
    const NSRect px = [v convertRectToBacking:b];
    const float  scale = v.window ? (float)v.window.backingScaleFactor : 1.0f;
    const int fw = (int)lround(px.size.width), fh = (int)lround(px.size.height);
    if (fw != w->fb_w || fh != w->fb_h || scale != w->scale)
    {
        w->fb_w = fw;
        w->fb_h = fh;
        w->scale = scale;
        w->logical_w = (int)lround(b.size.width);
        w->logical_h = (int)lround(b.size.height);
        w->resized = true;
        if (v->st.metal)
        {
            // The drawable's size goes with the next frame's (a deferred change, as on Windows' WM_SIZE):
            // set here, outside any frame, and read by the backend when it asks for a drawable.
            v->st.metal.contentsScale = scale;
            v->st.metal.drawableSize  = CGSizeMake(fw, fh);
        }
        // GL: at the next frame (gl_begin).
        v->st.gl_resized = true;
    }
    w->configured = fw > 0 && fh > 0;
    notify_dirty(w);
}

float to_px(DilView* v, CGFloat pt) { return (float)(pt * (v.window ? v.window.backingScaleFactor : 1.0)); }

void pointer_at(DilView* v, NSEvent* e, float& x, float& y)
{
    const NSPoint p = [v convertPoint:e.locationInWindow fromView:nil];
    x = to_px(v, p.x);
    y = to_px(v, p.y);
}

// What an Automatic drag starts from: the last press or drag
// of the mouse, and the view it was in; and who hears that it ended.
NSEvent* g_drag_event = nil;
DilView* g_drag_view  = nil;
void (*g_drag_ended)(bool dropped) = nullptr;

// Every view that takes drops: the main window's and each Window element's.
NSHashTable* g_drop_views = nil;

uint8_t button_of(NSEvent* e)
{
    switch (e.buttonNumber)
    {
    case 0: return dil::kLeftButton;
    case 1: return dil::kRightButton;
    case 2: return dil::kMiddleButton;
    default: return 0;
    }
}

} // namespace
} // namespace mac
} // namespace desktop
} // namespace dil

@implementation DilView

- (BOOL)isFlipped { return YES; }

// ---- drags from other apps (NSDraggingDestination) ---------------------------
// What the drag carries is read at the drop; while it hovers, only where it is.

- (dil::Vec2)dragPoint:(id<NSDraggingInfo>)info
{
    const NSPoint p = [self convertPoint:info.draggingLocation fromView:nil];
    return dil::Vec2(mac::to_px(self, p.x), mac::to_px(self, p.y));
}

// The Window element's this view shows, null for the main window's
// (a Window's window takes drops too).
- (const dil::WindowState*)dropWindow
{
    if (st.main)
        return nullptr;
    for (dil::desktop::host::NativeWin* nw : dil::desktop::host::native_windows())
        if (nw->win == st.win && nw->kind == dil::desktop::host::NativeWin::Kind::Window)
            return nw->w;
    return nullptr;
}

- (NSDragOperation)dragVerdict:(id<NSDraggingInfo>)info
{
    mac::loop::request();
    return dil::external_drag_over([self dragPoint:info], [self dropWindow]) ? NSDragOperationCopy
                                                                             : NSDragOperationNone;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info
{
    dil::external_drag_enter([self dragPoint:info], [self dropWindow]);
    return [self dragVerdict:info];
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info
{
    dil::external_drag_move([self dragPoint:info], [self dropWindow]);
    return [self dragVerdict:info];
}

- (void)draggingExited:(id<NSDraggingInfo>)info
{
    (void)info;
    dil::external_drag_leave();
    mac::loop::request();
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)info
{
    NSPasteboard* pb = info.draggingPasteboard;
    std::vector<std::string> files;
    NSArray<NSURL*>* urls = [pb readObjectsForClasses:@[ NSURL.class ]
                                              options:@{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }];
    for (NSURL* u in urls)
        files.push_back(mac::utf8(u.path));
    std::string text;
    if (files.empty())
        if (NSString* s = [pb stringForType:NSPasteboardTypeString])
            text = mac::utf8(s);
    const BOOL took = dil::external_drag_drop([self dragPoint:info], files, text, [self dropWindow]) ? YES : NO;
    mac::loop::request();
    return took;
}

// ---- drags out of the app (NSDraggingSource) -----------------

- (NSDragOperation)draggingSession:(NSDraggingSession*)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context
{
    (void)session;
    (void)context;
    return NSDragOperationCopy;
}

- (void)draggingSession:(NSDraggingSession*)session endedAtPoint:(NSPoint)p operation:(NSDragOperation)op
{
    (void)session;
    (void)p;
    if (void (*ended)(bool) = mac::g_drag_ended)
    {
        mac::g_drag_ended = nullptr;
        ended(op != NSDragOperationNone);
    }
    mac::loop::request();
}
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)e { (void)e; return YES; }
- (BOOL)isOpaque { return !st.popup; }
- (BOOL)wantsUpdateLayer { return st.surface == mac::Surface::Metal; }
- (void)updateLayer { mac::notify_dirty(st.win); }

- (CALayer*)makeBackingLayer
{
    if (st.surface == mac::Surface::Metal)
    {
        CAMetalLayer* l = [CAMetalLayer layer];
        l.device          = MTLCreateSystemDefaultDevice();
        l.pixelFormat     = MTLPixelFormatBGRA8Unorm;
        l.framebufferOnly = NO;   // read back for --shot
        l.opaque          = !st.popup;
        l.presentsWithTransaction = NO;
        // The main window's frames are shown latest-wins: the display link paces its animation
        // (one frame a tick), and a frame drawn early for input (can_draw_for_input) replaces
        // the one queued before it rather than queueing behind it -- in order, it was shown a
        // refresh later anyway, and the queue only grew (2026-12-14). Other windows keep vsync.
        l.displaySyncEnabled = st.main ? NO : YES;
        l.allowsNextDrawableTimeout = YES;
        // A layer the size of the view in pixels.
        l.needsDisplayOnBoundsChange = YES;
        l.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
        st.metal = l;
        return l;
    }
    return [super makeBackingLayer];
}

- (void)setFrameSize:(NSSize)size
{
    [super setFrameSize:size];
    mac::update_size(self);
}

- (void)viewWillStartLiveResize
{
    [super viewWillStartLiveResize];
    // Each frame is shown in the transaction that resizes the window (frame_end), not a refresh after it.
    st.metal.presentsWithTransaction = YES;
}

- (void)viewDidEndLiveResize
{
    [super viewDidEndLiveResize];
    st.metal.presentsWithTransaction = NO;
    // The drag is over: the size it ended at, on a surface made afresh at the next frame (gl_begin).
    st.gl_resized = true;
    mac::update_size(self);
    mac::notify_dirty(st.win);
}

- (void)viewDidChangeBackingProperties
{
    [super viewDidChangeBackingProperties];
    mac::update_size(self);
}

- (void)viewDidMoveToWindow
{
    [super viewDidMoveToWindow];
    mac::update_size(self);
}

- (void)updateTrackingAreas
{
    if (tracking)
        [self removeTrackingArea:tracking];
    tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect
                                            options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved |
                                                    NSTrackingActiveAlways | NSTrackingInVisibleRect
                                              owner:self
                                           userInfo:nil];
    [self addTrackingArea:tracking];
    [super updateTrackingAreas];
}

// A tooltip lets every press through, and so does the see-through room round a popup: the window under it
// hears it, which closes the popup as a press beside it would.
- (NSView*)hitTest:(NSPoint)p
{
    if (st.popup)
    {
        if (st.passive)
            return nil;
        const NSPoint q = [self convertPoint:p fromView:self.superview];
        const float x = mac::to_px(self, q.x), y = mac::to_px(self, q.y);
        const dil::Rect c = st.content;
        if (c.w > 0.0f && (x < c.x || y < c.y || x >= c.x + c.w || y >= c.y + c.h))
            return nil;
    }
    return [super hitTest:p];
}

// ---- accessibility (M9): the main view is a group holding dil::a11y's nodes ----

- (BOOL)isAccessibilityElement { return st.main; }
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityGroupRole; }
- (NSArray*)accessibilityChildren
{
    if (!st.main)
        return [super accessibilityChildren];
    return (__bridge NSArray*)dil::desktop::mac::ax::children();
}
- (id)accessibilityHitTest:(NSPoint)p
{
    if (!st.main)
        return [super accessibilityHitTest:p];
    id e = (__bridge id)dil::desktop::mac::ax::hit(p.x, p.y);
    return e ?: self;
}
- (id)accessibilityFocusedUIElement
{
    if (!st.main)
        return [super accessibilityFocusedUIElement];
    id e = (__bridge id)dil::desktop::mac::ax::focused();
    return e ?: self;
}

// ---- the pointer -----------------------------------------------------------

- (void)movedTo:(NSEvent*)e
{
    if (!st.win)
        return;
    float x, y;
    mac::pointer_at(self, e, x, y);
    st.win->in.x = x;
    st.win->in.y = y;
    st.win->in.valid = true;
    st.win->pointer_inside = true;
    mac::notify_dirty(st.win);
}

- (void)button:(NSEvent*)e down:(BOOL)down
{
    if (!st.win)
        return;
    const double t = mac::now_seconds();
    // Buttons 4 and 5 (the side buttons): Back and Forward, as on Linux (decision 11).
    if (e.buttonNumber == 3)
    {
        mac::deliver_back_button(down, t, st.win->session);
        mac::notify_dirty(st.win);
        return;
    }
    if (e.buttonNumber == 4)
    {
        dil::input::key(down, dil::keys::Key_Forward, 0, "", false, t, st.win->session);
        mac::notify_dirty(st.win);
        return;
    }
    uint8_t b = mac::button_of(e);
    if (!b)
        return;
    if (b == dil::kLeftButton)
    {
        if (down)
            ctrlRight = (e.modifierFlags & NSEventModifierFlagControl) != 0;
        if (ctrlRight)
            b = dil::kRightButton;
        if (!down)
            ctrlRight = NO;
    }
    float x, y;
    mac::pointer_at(self, e, x, y);
    // Capped as X11's and Wayland's are: a host that draws no frames (minimised,
    // occluded) takes none of them, and the list grew without end.
    if (st.win->in.changes.size() < 256)
        st.win->in.changes.push_back({ (bool)down, x, y, b, dil::keys::from_host(mac::dil_mods_from_mac(e.modifierFlags)) });
    st.win->in.x = x;
    st.win->in.y = y;
    st.win->in.valid = true;
    // A press in the main window closes the popups that a press elsewhere closes; their windows hear none.
    mac::notify_dirty(st.win);
}

- (void)mouseDown:(NSEvent*)e
{
    mac::g_drag_event = e;   // what an Automatic drag would start from
    mac::g_drag_view  = self;
    // Smart zoom's sibling: a double-click is two presses, which DIL tells apart itself.
    if (!st.popup)
        [self.window makeFirstResponder:self];
    [self button:e down:YES];
}
- (void)mouseUp:(NSEvent*)e { [self button:e down:NO]; }
- (void)rightMouseDown:(NSEvent*)e { [self button:e down:YES]; }
- (void)rightMouseUp:(NSEvent*)e { [self button:e down:NO]; }
- (void)otherMouseDown:(NSEvent*)e { [self button:e down:YES]; }
- (void)otherMouseUp:(NSEvent*)e { [self button:e down:NO]; }
- (void)mouseMoved:(NSEvent*)e { [self movedTo:e]; }
- (void)mouseDragged:(NSEvent*)e
{
    mac::g_drag_event = e;
    mac::g_drag_view  = self;
    [self movedTo:e];
}
- (void)rightMouseDragged:(NSEvent*)e { [self movedTo:e]; }
- (void)otherMouseDragged:(NSEvent*)e { [self movedTo:e]; }
- (void)mouseEntered:(NSEvent*)e { [self movedTo:e]; }
- (void)mouseExited:(NSEvent*)e
{
    (void)e;
    if (!st.win)
        return;
    st.win->pointer_inside = false;
    st.win->pointer_left = true;
    mac::notify_dirty(st.win);
}

// A wheel: notches, as Windows counts them (positive is away from the person). A trackpad's precise deltas
// are in points: 40 to a notch, as Linux takes a touchpad's pixels.
- (void)scrollWheel:(NSEvent*)e
{
    if (!st.win)
        return;
    float x, y;
    mac::pointer_at(self, e, x, y);
    st.win->in.x = x;
    st.win->in.y = y;
    st.win->in.valid = true;
    float dx = (float)e.scrollingDeltaX, dy = (float)e.scrollingDeltaY;
    if (e.hasPreciseScrollingDeltas)
    {
        dx /= 40.0f;
        dy /= 40.0f;
    }
    st.win->in.wheel_y += dy;
    st.win->in.wheel_x -= dx;
    mac::notify_dirty(st.win);
}

// ---- the trackpad's gestures: two touch points a pinch handler can hear -----

- (void)gestureBegin:(NSEvent*)e
{
    float x, y;
    mac::pointer_at(self, e, x, y);
    g_cx = x;
    g_cy = y;
    g_span = 100.0f * (st.win ? st.win->scale : 1.0f);
    g_angle = 0.0f;
    gesturing = YES;
    const double t = mac::now_seconds();
    dil::input::Session* s = st.win ? st.win->session : nullptr;
    dil::input::press(100, g_cx - g_span * 0.5f, g_cy, t, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f, s);
    dil::input::press(101, g_cx + g_span * 0.5f, g_cy, t, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f, s);
}

- (void)gestureMove
{
    const double t = mac::now_seconds();
    dil::input::Session* s = st.win ? st.win->session : nullptr;
    const float r = g_span * 0.5f, c = cosf(g_angle), sn = sinf(g_angle);
    dil::input::move(100, g_cx - r * c, g_cy + r * sn, t, dil::PointerDevice::Touch, 1.0f, s);
    dil::input::move(101, g_cx + r * c, g_cy - r * sn, t, dil::PointerDevice::Touch, 1.0f, s);
    mac::notify_dirty(st.win);
}

- (void)gestureEnd
{
    if (!gesturing)
        return;
    gesturing = NO;
    const double t = mac::now_seconds();
    dil::input::Session* s = st.win ? st.win->session : nullptr;
    const float r = g_span * 0.5f, c = cosf(g_angle), sn = sinf(g_angle);
    dil::input::release(100, g_cx - r * c, g_cy + r * sn, t, dil::PointerDevice::Touch, dil::kLeftButton, s);
    dil::input::release(101, g_cx + r * c, g_cy - r * sn, t, dil::PointerDevice::Touch, dil::kLeftButton, s);
    mac::notify_dirty(st.win);
}

- (void)magnifyWithEvent:(NSEvent*)e
{
    if (e.phase & NSEventPhaseBegan || !gesturing)
        [self gestureBegin:e];
    g_span *= (float)(1.0 + e.magnification);
    g_span = std::max(g_span, 4.0f);
    [self gestureMove];
    if (e.phase & (NSEventPhaseEnded | NSEventPhaseCancelled))
        [self gestureEnd];
}

- (void)rotateWithEvent:(NSEvent*)e
{
    if (e.phase & NSEventPhaseBegan || !gesturing)
        [self gestureBegin:e];
    g_angle += (float)(e.rotation * M_PI / 180.0);
    [self gestureMove];
    if (e.phase & (NSEventPhaseEnded | NSEventPhaseCancelled))
        [self gestureEnd];
}

// Smart zoom (a two-finger double tap): a double-click where the pointer is.
- (void)smartMagnifyWithEvent:(NSEvent*)e
{
    if (!st.win)
        return;
    float x, y;
    mac::pointer_at(self, e, x, y);
    for (int i = 0; i < 2 && st.win->in.changes.size() < 254; ++i)
    {
        st.win->in.changes.push_back({ true, x, y, dil::kLeftButton });
        st.win->in.changes.push_back({ false, x, y, dil::kLeftButton });
    }
    mac::notify_dirty(st.win);
}

// A swipe right with two fingers (or three, as the system is set): Back (decision 11).
- (BOOL)wantsScrollEventsForSwipeTrackingOnAxis:(NSEventGestureAxis)axis
{
    return axis == NSEventGestureAxisHorizontal;
}

- (void)swipeWithEvent:(NSEvent*)e
{
    if (e.deltaX > 0 && st.win)
    {
        const double t = mac::now_seconds();
        mac::deliver_back_button(true, t, st.win->session);
        mac::deliver_back_button(false, t, st.win->session);
        mac::notify_dirty(st.win);
    }
}

// ---- keys -------------------------------------------------------------------

- (void)deliverKey:(NSEvent*)e down:(BOOL)down text:(const char*)text
{
    if (!st.win)
        return;
    // A modifier's flagsChanged event is no key-down/up: AppKit's character accessors raise on it (an exception
    // out of every Shift press), and dil_key_from_mac names those keys by code before it reads any character.
    std::u32string bare = e.type == NSEventTypeFlagsChanged ? std::u32string()
                                                            : mac::u32_of([e charactersByApplyingModifiers:0]);
    bool keypad = false;
    int  key = mac::dil_key_from_mac(e.keyCode, bare, keypad);
    if (!key)
        return;
    int mods = mac::dil_mods_from_mac(e.modifierFlags);
    if (keypad)
        mods |= dil::keys::KeypadModifier;
    if (key == dil::keys::Key_Tab && (mods & dil::keys::ShiftModifier))
        key = dil::keys::Key_Backtab;
    mods = dil::keys::from_host(mods);
    // ⌘[ is Back, as in Safari and Finder (decision 11); Esc is Back through DIL's own route already.
    if (key == '[' && (mods & ~dil::keys::ShiftModifier) == dil::keys::ControlModifier)
    {
        key  = dil::keys::Key_Back;
        mods = 0;
    }
    dhost::deliver_key(key, mods, text, down, down && e.ARepeat, mac::now_seconds(), st.win->session);
    mac::notify_dirty(st.win);
}

// What a key types when no input method has it: Option's characters are text (å, ©), Command and Control are
// shortcuts, and the function keys' private-use characters are not text.
- (std::string)plainText:(NSEvent*)e
{
    if (e.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl))
        return std::string();
    std::u32string s = mac::u32_of(e.characters);
    std::u32string out;
    for (char32_t c : s)
        if (c >= 0x20 && c != 0x7f && !(c >= 0xF700 && c <= 0xF8FF))
            out.push_back(c);
    return dil::utf8_of(out);
}

- (void)keyDown:(NSEvent*)e
{
    // Command and Control are shortcuts, never the input method's; nor is a key while nothing edits.
    const bool shortcut = (e.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) != 0;
    if (mac::g_ime_target && !shortcut)
    {
        in_key_down = YES;
        key_used = NO;
        const BOOL had_marked = marked.length > 0;
        [self interpretKeyEvents:@[ e ]];
        in_key_down = NO;
        // The input method composed with it (marked text came or went): no key event.
        if (key_used || had_marked || marked.length > 0)
            return;
    }
    const std::string text = [self plainText:e];
    [self deliverKey:e down:YES text:text.c_str()];
}

- (void)keyUp:(NSEvent*)e { [self deliverKey:e down:NO text:""]; }

- (void)flagsChanged:(NSEvent*)e
{
    // A modifier pressed or released: which one, and whether its flag is now on.
    unsigned long bit = 0;
    switch (e.keyCode)
    {
    case kVK_Shift: case kVK_RightShift:     bit = NSEventModifierFlagShift; break;
    case kVK_Control: case kVK_RightControl: bit = NSEventModifierFlagControl; break;
    case kVK_Option: case kVK_RightOption:   bit = NSEventModifierFlagOption; break;
    case kVK_Command: case kVK_RightCommand: bit = NSEventModifierFlagCommand; break;
    case kVK_CapsLock:                       bit = NSEventModifierFlagCapsLock; break;
    default: return;
    }
    [self deliverKey:e down:(e.modifierFlags & bit) != 0 text:""];
}

// Esc and ⌘. reach here through interpretKeyEvents; everything else comes through the menus.
- (void)cancelOperation:(id)sender { (void)sender; }

// ---- NSTextInputClient --------------------------------------------------------

- (void)insertText:(id)string replacementRange:(NSRange)range
{
    (void)range;
    NSString* s = [string isKindOfClass:[NSAttributedString class]] ? [string string] : string;
    const BOOL was_marked = marked.length > 0;
    marked = nil;
    dil::TextInput* e = mac::g_ime_target;
    if (!e)
        return;
    // A plain key typed straight through (no composition): a key event with its text, so a key handler hears it
    // as it would anywhere else.
    if (in_key_down && !was_marked && s.length == 1)
    {
        key_used = NO;
        return;   // keyDown delivers it
    }
    key_used = YES;
    e->set_preedit(std::u32string());
    e->commit(mac::u32_of(s));
    mac::notify_dirty(st.win);
}

- (void)doCommandBySelector:(SEL)sel
{
    (void)sel;
    // Not text: keyDown delivers the key itself (arrows, Return, Backspace...).
    key_used = NO;
}

- (void)setMarkedText:(id)string selectedRange:(NSRange)sel replacementRange:(NSRange)rep
{
    (void)sel;
    (void)rep;
    NSString* s = [string isKindOfClass:[NSAttributedString class]] ? [string string] : string;
    marked = s.length ? [[NSMutableAttributedString alloc] initWithString:s] : nil;
    key_used = YES;
    if (dil::TextInput* e = mac::g_ime_target)
        e->set_preedit(mac::u32_of(s));
    mac::notify_dirty(st.win);
}

- (void)unmarkText
{
    if (dil::TextInput* e = mac::g_ime_target)
    {
        if (marked.length)
            e->commit(mac::u32_of(marked.string));
        e->set_preedit(std::u32string());
    }
    marked = nil;
    mac::notify_dirty(st.win);
}

- (NSRange)selectedRange
{
    dil::TextInput* e = mac::g_ime_target;
    if (!e)
        return NSMakeRange(NSNotFound, 0);
    const int a = std::min(e->selection_start(), e->selection_end());
    const int b = std::max(e->selection_start(), e->selection_end());
    const std::string text = e->text();
    if (a == b)
        return NSMakeRange(mac::u16_at(text, e->cursor_position()), 0);
    const NSUInteger ua = mac::u16_at(text, a), ub = mac::u16_at(text, b);
    return NSMakeRange(ua, ub - ua);
}

- (NSRange)markedRange
{
    dil::TextInput* e = mac::g_ime_target;
    if (!e || !marked.length)
        return NSMakeRange(NSNotFound, 0);
    return NSMakeRange(mac::u16_at(e->text(), e->cursor_position()), marked.length);
}

- (BOOL)hasMarkedText { return marked.length > 0; }

- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actual
{
    dil::TextInput* e = mac::g_ime_target;
    if (!e)
        return nil;
    NSString* all = mac::ns(e->text());
    if (range.location >= all.length)
        return nil;
    range.length = std::min(range.length, all.length - range.location);
    if (actual)
        *actual = range;
    return [[NSAttributedString alloc] initWithString:[all substringWithRange:range]];
}

- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText { return @[]; }

// The caret in screen coordinates: where the candidate window and the accent popup go.
- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actual
{
    if (actual)
        *actual = range;
    dil::TextInput* e = mac::g_ime_target;
    const float s = st.win && st.win->scale > 0.0f ? st.win->scale : 1.0f;
    NSRect r = NSMakeRect(0, 0, 1, 16);
    if (e)
    {
        const dil::Rect c = e->ime_caret_rect();
        r = NSMakeRect(c.x / s, c.y / s, 1, std::max(1.0f, c.h / s));
    }
    r = [self convertRect:r toView:nil];
    return [self.window convertRectToScreen:r];
}

- (NSUInteger)characterIndexForPoint:(NSPoint)p { (void)p; return NSNotFound; }

@end

//=============================================================================
// Windows
//=============================================================================

@interface DilWindow : NSWindow
@property(nonatomic) BOOL dilPopup;
@end

@implementation DilWindow
- (BOOL)canBecomeKeyWindow { return !self.dilPopup; }
- (BOOL)canBecomeMainWindow { return !self.dilPopup; }
@end

// An AppBarWindow's window: a borderless non-activating panel, so a click on the bar leaves the app the user
// is in active (as Explorer's taskbar does), and the key window only when the bar takes the keyboard.
@interface DilBarPanel : NSPanel
@property(nonatomic) BOOL dilTakesFocus;
@end

// A popup's window (a menu, a combo box's list, a tooltip): a non-activating
// panel, as a native menu is -- a click on it does not make this app the
// active one first. As a plain window, a menu of a bar (whose app is never
// active) took the click that picked an item as the app's activation, now
// and then, and the item never fired (2026-12-03). It never takes the
// keyboard either: a popup's keys are its owner's.
@interface DilPopupPanel : NSPanel
@end

@implementation DilPopupPanel
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

@implementation DilBarPanel
- (BOOL)canBecomeKeyWindow { return self.dilTakesFocus; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

@interface DilWindowDelegate : NSObject <NSWindowDelegate>
{
@public
    mac::Window* win;
    DilView* view;
    BOOL main;
}
@end

@implementation DilWindowDelegate

- (BOOL)windowShouldClose:(NSWindow*)sender
{
    (void)sender;
    if (win)
    {
        win->close_requested = true;
        mac::notify_dirty(win);
    }
    // The host (or the Window element's onClosing) decides; it closes the window itself.
    return NO;
}

- (void)windowDidBecomeKey:(NSNotification*)n
{
    (void)n;
    if (!win)
        return;
    win->active = true;
    // Now, and again once the click that made it key is handled: AppKit orders the window front after this.
    __weak NSWindow* w = n.object;
    mac::keep_owned_above(w);
    dispatch_async(dispatch_get_main_queue(), ^{ mac::keep_owned_above(w); });
    mac::notify_dirty(win);
}

- (void)windowDidResignKey:(NSNotification*)n
{
    (void)n;
    if (!win)
        return;
    win->active = false;
    if (main)
        dhost::dismiss_popup_windows();
    mac::notify_dirty(win);
}

- (void)windowDidMiniaturize:(NSNotification*)n { (void)n; if (win) { win->suspended = true; mac::notify_dirty(win); } }
- (void)windowDidDeminiaturize:(NSNotification*)n { (void)n; if (win) { win->suspended = false; mac::notify_dirty(win); } }
- (void)windowDidEnterFullScreen:(NSNotification*)n { (void)n; if (win) { win->fullscreen = true; win->resized = true; mac::notify_dirty(win); } }
- (void)windowDidExitFullScreen:(NSNotification*)n { (void)n; if (win) { win->fullscreen = false; win->resized = true; mac::notify_dirty(win); } }
- (void)windowDidMove:(NSNotification*)n
{
    (void)n;
    if (!win)
        return;
    if (main)
        dhost::dismiss_popup_windows();
    else
    {
        mac::note_position(win, n.object);
        // After this move is done with, not inside it.
        __weak NSWindow* moved = n.object;
        dispatch_async(dispatch_get_main_queue(), ^{ mac::keep_bar_docked(moved); });
    }
    win->resized = true;   // the geometry to remember
    mac::notify_dirty(win);
}
- (void)windowDidResize:(NSNotification*)n
{
    NSWindow* w = n.object;
    if (win)
        win->maximised = w.zoomed;
    if (win && !main)
        mac::note_position(win, w);   // resized from the top or the left: the top-left corner moved
    mac::update_size(view);
    if (view.inLiveResize)
        mac::resize_frame();
}
// A drag of the window's edge, which no view is told of: its menus close, as on Windows (WM_ENTERSIZEMOVE).
- (void)windowWillStartLiveResize:(NSNotification*)n
{
    (void)n;
    dhost::dismiss_popup_windows();
    mac::notify_dirty(win);
}
- (void)windowDidChangeBackingProperties:(NSNotification*)n { (void)n; mac::update_size(view); }
- (void)windowDidChangeScreen:(NSNotification*)n
{
    (void)n;
    mac::update_size(view);
    if (main)
        mac::loop::animate(false);
}
- (void)windowDidChangeOcclusionState:(NSNotification*)n
{
    NSWindow* w = n.object;
    if (!win)
        return;
    const bool visible = (w.occlusionState & NSWindowOcclusionStateVisible) != 0;
    if (!w.miniaturized)
        win->suspended = !visible;
    mac::notify_dirty(win);
}
@end

namespace dil {
namespace desktop {
namespace mac {
namespace {

NSOpenGLContext* g_share_gl = nil;   // the main window's: every other context shares its objects

NSOpenGLContext* make_gl(DilView* v)
{
    NSOpenGLPixelFormatAttribute attrs[] = {
        NSOpenGLPFAOpenGLProfile, NSOpenGLProfileVersion4_1Core,
        NSOpenGLPFAColorSize, 24, NSOpenGLPFAAlphaSize, 8,
        NSOpenGLPFADoubleBuffer, NSOpenGLPFAAllowOfflineRenderers, NSOpenGLPFAAccelerated,
        0 };
    NSOpenGLPixelFormat* pf = [[NSOpenGLPixelFormat alloc] initWithAttributes:attrs];
    if (!pf)
    {
        // No GPU (a virtual machine): Apple's software renderer, which is still 4.1 core.
        attrs[sizeof attrs / sizeof attrs[0] - 2] = 0;
        pf = [[NSOpenGLPixelFormat alloc] initWithAttributes:attrs];
    }
    if (!pf)
    {
        LOGE("no OpenGL 4.1 core pixel format");
        return nil;
    }
    NSOpenGLContext* ctx = [[NSOpenGLContext alloc] initWithFormat:pf shareContext:g_share_gl];
    if (!ctx)
        return nil;
    // Frames are paced by the display link (loop::animate), not by a blocking swap.
    GLint zero = 0;
    [ctx setValues:&zero forParameter:NSOpenGLContextParameterSwapInterval];
    if (v->st.popup)
    {
        GLint opaque = 0;
        [ctx setValues:&opaque forParameter:NSOpenGLContextParameterSurfaceOpacity];
    }
    v.wantsBestResolutionOpenGLSurface = YES;
    ctx.view = v;
    return ctx;
}

// An Automatic drag of ours going out: an NSDraggingSession
// from the last press or drag of the mouse, with Drag.mimeData as one
// pasteboard item -- text/plain as the string, text/html as HTML, any other
// MIME type as the UTI UTType makes of it -- and each URL an item of its own,
// so Finder takes a file URL as the file. No picture: the cursor says it.
bool drag_out(const dil::DragOut& out)
{
    DilView* const v = g_drag_view;
    NSEvent* const e = g_drag_event;
    if (!v || !e || !v.window || e.window != v.window)
        return false;
    const NSPoint at    = [v convertPoint:e.locationInWindow fromView:nil];
    const NSRect  frame = NSMakeRect(at.x - 16, at.y - 16, 32, 32);
    NSMutableArray<NSDraggingItem*>* items = [NSMutableArray array];
    NSMutableArray<NSPasteboardType>* types = [NSMutableArray array];
    if (!out.data.empty())
    {
        NSPasteboardItem* pi = [[NSPasteboardItem alloc] init];
        for (const auto& kv : out.data)
        {
            NSData* d = [NSData dataWithBytes:kv.second.data() length:kv.second.size()];
            NSPasteboardType t = nil;
            if (kv.first == "text/plain")
                t = NSPasteboardTypeString;
            else if (kv.first == "text/html")
                t = NSPasteboardTypeHTML;
            else if (UTType* u = [UTType typeWithMIMEType:ns(kv.first)])
                t = u.identifier;
            if (!t)
                continue;
            if (t == NSPasteboardTypeString)
                [pi setString:ns(kv.second) forType:t];
            else
                [pi setData:d forType:t];
            [types addObject:t];
        }
        NSDraggingItem* di = [[NSDraggingItem alloc] initWithPasteboardWriter:pi];
        [di setDraggingFrame:frame contents:nil];
        [items addObject:di];
    }
    for (const std::string& u : out.urls)
    {
        NSURL* url = [NSURL URLWithString:ns(u)];
        if (!url)
            continue;
        NSDraggingItem* di = [[NSDraggingItem alloc] initWithPasteboardWriter:url];
        [di setDraggingFrame:frame contents:nil];
        [items addObject:di];
        [types addObject:url.isFileURL ? NSPasteboardTypeFileURL : NSPasteboardTypeURL];
    }
    if (!items.count)
        return false;
    // Our own windows take what it carries, so it lands on our DropAreas too.
    for (DilView* dv in g_drop_views)
    {
        NSMutableArray<NSPasteboardType>* all = [NSMutableArray arrayWithArray:dv.registeredDraggedTypes];
        for (NSPasteboardType t in types)
            if (![all containsObject:t])
                [all addObject:t];
        [dv registerForDraggedTypes:all];
    }
    g_drag_ended = out.ended;
    // AppKit's loop has the mouse from here: the press DIL held ends as a cancel.
    if (v->st.win)
    {
        v->st.win->in.cancel = true;
        notify_dirty(v->st.win);
    }
    NSDraggingSession* s = [v beginDraggingSessionWithItems:items event:e source:v];
    if (!s)
    {
        g_drag_ended = nullptr;
        return false;
    }
    s.animatesToStartingPositionsOnCancelOrFail = NO;
    return true;
}

DilView* make_view(Window* win, Surface surface, bool main, bool popup)
{
    DilView* v = [[DilView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
    v->st.win = win;
    v->st.main = main;
    v->st.popup = popup;
    v->st.surface = surface;
    v.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    if (surface == Surface::Metal)
        v.wantsLayer = YES;   // makeBackingLayer: a CAMetalLayer
    v.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
    // A frame of another size than the view (none could be drawn for a resize) is not stretched to it.
    v.layerContentsPlacement = NSViewLayerContentsPlacementTopLeft;
    // Files and text dragged in from other apps, onto a DropArea:
    // the main window's, and a Window element's, each in its own px.
    if (!popup)
    {
        [v registerForDraggedTypes:@[ NSPasteboardTypeFileURL, NSPasteboardTypeString ]];
        if (!g_drop_views)
            g_drop_views = [NSHashTable weakObjectsHashTable];
        [g_drop_views addObject:v];
    }
    // The main window's carries Automatic drags out.
    if (main && !popup)
        dil::set_drag_out_host(&drag_out);
    return v;
}

// Points on the main screen's top-left -> Cocoa's bottom-left screen space.
CGFloat primary_height() { return NSScreen.screens.count ? NSScreen.screens[0].frame.size.height : 0; }

//-----------------------------------------------------------------------------
// A child window: a Window element's, or a popup's
//-----------------------------------------------------------------------------

std::vector<CocoaChild*> g_children;

class CocoaChild final : public Child
{
public:
    NSWindow*          w = nil;
    DilView*           view = nil;
    DilWindowDelegate* del = nil;
    Window             win;
    bool               popup = false;
    NSWindow*          owner = nil;
    // A Window element's: the window it is kept above (its owner's, or the main one), nil when independent.
    __weak NSWindow*   above = nil;
    // An AppBarWindow's: docked again at the next frame (its screens, Space or the app in front changed),
    // and stepped aside (ordered out) for a full-screen app.
    bool               bar = false;
    bool               bar_stale = false;
    bool               bar_aside = false;
    bool               bar_shown = false;
    // Where dock() put it: put back there after AppKit orders it front. As
    // it shows, AppKit may move a panel off the screen's bottom edge (a bar
    // started while the Dock was already hidden sat 20 points up, a gap under
    // it; 2026-12-02). Not by overriding constrainFrameRect:toScreen:, which
    // left the bar's menus deaf to clicks.
    NSRect             bar_rect = NSZeroRect;
    void keep_docked()
    {
        if (bar && bar_rect.size.width > 0 && !NSEqualRects(w.frame, bar_rect))
            [w setFrame:bar_rect display:YES];
    }

    CocoaChild() { g_children.push_back(this); }
    ~CocoaChild() override
    {
        g_children.erase(std::remove(g_children.begin(), g_children.end(), this), g_children.end());
        if (w)
        {
            if (owner)
                [owner removeChildWindow:w];
            w.delegate = nil;
            [w orderOut:nil];
            [w close];
        }
        view->st.win = nullptr;
        // its context lets go of the view before the view goes (see ~CocoaDisplay)
        if (view->st.gl)
        {
            [view->st.gl clearDrawable];
            view->st.gl = nil;
        }
    }
    Window& window() override { return win; }
    bool make_current() override
    {
        if (!view->st.gl)
            return view->st.metal != nil;
        gl_begin(view);
        return true;
    }
    bool swap() override
    {
        if (view->st.gl)
            [view->st.gl flushBuffer];
        if (popup)
        {
            // AppKit casts a see-through window's shadow from what it last showed, worked out when it was
            // ordered in and not again: the shadow of a frame that never landed (none, or the whole window,
            // square) instead of the round card. Again once this frame is on screen -- a Metal one is
            // presented after the GPU is done with it, so a little later.
            __weak NSWindow* ww = w;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
                [ww invalidateShadow];
            });
        }
        return true;
    }
    bool can_draw() override { return true; }
    void set_title(const std::string& t) override { w.title = ns(t); }
    void resize(int lw, int lh) override
    {
        NSRect f = [w contentRectForFrameRect:w.frame];
        const CGFloat top = f.origin.y + f.size.height;
        f.size = NSMakeSize(lw, lh);
        f.origin.y = top - lh;
        [w setFrame:[w frameRectForContentRect:f] display:YES];
    }
    void move(int lx, int ly) override
    {
        NSRect f = [w contentRectForFrameRect:w.frame];
        f.origin = NSMakePoint(lx, primary_height() - ly - f.size.height);
        [w setFrame:[w frameRectForContentRect:f] display:YES];
    }
    void show() override
    {
        if (popup || bar)
        {
            bar_shown = bar;
            if (!bar_aside)
                [w orderFront:nil];
            keep_docked();
            return;
        }
        [w makeKeyAndOrderFront:nil];
    }
    void set_fullscreen(bool on) override
    {
        if (((w.styleMask & NSWindowStyleMaskFullScreen) != 0) != on)
            [w toggleFullScreen:nil];
    }
    void set_maximised(bool on) override
    {
        if ((bool)w.zoomed != on)
            [w zoom:nil];
    }
    void minimise() override { [w miniaturize:nil]; }
    void raise() override
    {
        if (bar)
        {
            if (!bar_aside)
                [w orderFront:nil];
            return;
        }
        // An app in the background (an agent, a bar's menu) is brought forward with it: raised alone, the
        // window would be key in an inactive app, and deaf to the keyboard.
        if (!NSApp.active)
            [NSApp activateIgnoringOtherApps:YES];
        [w makeKeyAndOrderFront:nil];
    }
    bool dock(int edge, int thickness, bool hide_for_full, const std::string& screen, int& x, int& y, int& ww,
              int& hh, bool& full_app) override;
    bool dock_stale() override { return bar_stale; }
    void* native_handle() override { return (__bridge void*)w; }
    // As the main window's set_size_limits(): the content's min and max
    // size, and a window outside them resized into them keeping its top-left
    // corner. (Not yet compiled or run on macOS.)
    void set_size_limits(int min_w, int min_h, int max_w, int max_h) override
    {
        if (!w)
            return;
        const CGFloat lo_w = (CGFloat)std::max(1, min_w), lo_h = (CGFloat)std::max(1, min_h);
        const CGFloat hi_w = max_w > 0 ? (CGFloat)std::max(max_w, min_w) : CGFLOAT_MAX;
        const CGFloat hi_h = max_h > 0 ? (CGFloat)std::max(max_h, min_h) : CGFLOAT_MAX;
        w.contentMinSize = NSMakeSize(lo_w, lo_h);
        w.contentMaxSize = NSMakeSize(hi_w, hi_h);
        if ((w.styleMask & NSWindowStyleMaskFullScreen) != 0 || w.zoomed)
            return;
        NSRect cr = [w contentRectForFrameRect:w.frame];
        const CGFloat nw = std::min(std::max(cr.size.width, lo_w), hi_w);
        const CGFloat nh = std::min(std::max(cr.size.height, lo_h), hi_h);
        if (nw == cr.size.width && nh == cr.size.height)
            return;
        cr.origin.y += cr.size.height - nh;   // AppKit's origin is the bottom-left
        cr.size = NSMakeSize(nw, nh);
        [w setFrame:[w frameRectForContentRect:cr] display:YES];
    }
};

// Where a Window element's window is: its content's top-left on the desktop, in the main window's pixels (as
// X11 reports it; move() takes the same corner in points).
void note_position(Window* win, NSWindow* w)
{
    if (!win || !w)
        return;
    const NSRect  cr = [w contentRectForFrameRect:w.frame];
    const CGFloat k  = g_main_window && g_main_window.backingScaleFactor > 0 ? g_main_window.backingScaleFactor : 1.0;
    win->x       = (int)lround(cr.origin.x * k);
    win->y       = (int)lround((primary_height() - (cr.origin.y + cr.size.height)) * k);
    win->has_pos = true;
}

// A window that came to the front takes the Windows that belong to it, and theirs, along above it: what an
// owner is on Windows and WM_TRANSIENT_FOR on X11. (A child window of AppKit's would move with it as well.)
void keep_owned_above(NSWindow* owner)
{
    if (!owner)
        return;
    for (CocoaChild* c : std::vector<CocoaChild*>(g_children))
        if (!c->popup && c->above == owner && c->w.visible && !c->w.miniaturized)
        {
            [c->w orderWindow:NSWindowAbove relativeTo:owner.windowNumber];
            keep_owned_above(c->w);
        }
}

//-----------------------------------------------------------------------------
// The display
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
// The screens there are
//-----------------------------------------------------------------------------
//
// NSScreen.screens, the one with the menu bar first, in points (as
// device-independent pixels) on a desktop whose origin is the top left of
// that first screen. The name is the screen's localized name; the
// manufacturer is its EISA id, the three letters EDID would give; model and
// serial number are CoreGraphics' numbers.

NSWindow* window_for(const dil::WindowState* w)
{
    if (!w)
        return g_main_window;
    for (host::NativeWin* nw : host::native_windows())
        if (nw->kind == host::NativeWin::Kind::Window && nw->w == w && nw->child)
            return static_cast<CocoaChild*>(nw->child.get())->w;
    return nil;
}

// A screen's name as dil::screen lists it: its localized name, with " (2)", " (3)" after the second and later
// of screens that share one (two monitors of one model), so each names one screen -- what an AppBarWindow
// docks on.
std::string screen_name(NSScreen* s)
{
    auto plain = [](NSScreen* x) {
        if (@available(macOS 10.15, *))
            return utf8(x.localizedName);
        return std::string();
    };
    const std::string base = plain(s);
    int before = 0;
    for (NSScreen* o in NSScreen.screens)
    {
        if (o == s)
            break;
        if (plain(o) == base)
            ++before;
    }
    return before ? base + " (" + std::to_string(before + 1) + ")" : base;
}

void read_screens()
{
    std::vector<dil::screen::Info> list;
    const CGFloat top = primary_height();
    for (NSScreen* s in NSScreen.screens)
    {
        dil::screen::Info i;
        i.name = screen_name(s);
        const NSRect f = s.frame, v = s.visibleFrame;
        i.x            = (float)f.origin.x;
        i.y            = (float)(top - (f.origin.y + f.size.height));
        i.width        = (float)f.size.width;
        i.height       = (float)f.size.height;
        i.avail_x      = (float)v.origin.x;
        i.avail_y      = (float)(top - (v.origin.y + v.size.height));
        i.avail_width  = (float)v.size.width;
        i.avail_height = (float)v.size.height;
        i.device_pixel_ratio = (float)s.backingScaleFactor;
        NSNumber* number = s.deviceDescription[@"NSScreenNumber"];
        const CGDirectDisplayID d = number ? (CGDirectDisplayID)number.unsignedIntValue : 0;
        if (d)
        {
            const uint32_t v16 = CGDisplayVendorNumber(d) & 0xFFFF;
            if (v16 && v16 != 0xFFFF)
            {
                const char maker[4] = { (char)('A' - 1 + ((v16 >> 10) & 31)), (char)('A' - 1 + ((v16 >> 5) & 31)),
                                        (char)('A' - 1 + (v16 & 31)), 0 };
                i.manufacturer = maker;
            }
            if (const uint32_t m = CGDisplayModelNumber(d))
                i.model = std::to_string(m);
            if (const uint32_t n = CGDisplaySerialNumber(d))
                i.serial_number = std::to_string(n);
            const CGSize mm = CGDisplayScreenSize(d);
            if (mm.width > 0)
                i.pixel_density = (float)(f.size.width * s.backingScaleFactor / mm.width);
        }
        list.push_back(i);
    }
    dil::screen::set_screens(list);
}

int screen_of_window(const dil::WindowState* w)
{
    NSWindow* win = window_for(w);
    NSScreen* s   = win ? win.screen : nil;
    const NSUInteger at = s ? [NSScreen.screens indexOfObject:s] : NSNotFound;
    return at == NSNotFound ? 0 : (int)at;
}

// Into the other screen's visible frame, as far from its corner as it was
// from this one's, and kept inside it.
void move_window_to_screen(const dil::WindowState* w, int i)
{
    NSWindow* win = window_for(w);
    NSArray<NSScreen*>* all = NSScreen.screens;
    if (!win || i < 0 || i >= (int)all.count)
        return;
    const NSRect from = (win.screen ?: all[0]).visibleFrame, to = all[(NSUInteger)i].visibleFrame;
    NSRect f = win.frame;
    f.origin.x = to.origin.x + (f.origin.x - from.origin.x);
    f.origin.y = to.origin.y + (f.origin.y - from.origin.y);
    if (f.origin.x + f.size.width > NSMaxX(to)) f.origin.x = NSMaxX(to) - f.size.width;
    if (f.origin.y + f.size.height > NSMaxY(to)) f.origin.y = NSMaxY(to) - f.size.height;
    if (f.origin.x < to.origin.x) f.origin.x = to.origin.x;
    if (f.origin.y < to.origin.y) f.origin.y = to.origin.y;
    [win setFrame:f display:YES];
    dil::screen::window_screen_changed();
}

//-----------------------------------------------------------------------------
// AppBarWindow (the Mac)
//-----------------------------------------------------------------------------
//
// macOS has no AppBar: nothing gives a strip of a screen up to a bar, so a bar
// only lies along its edge, over the windows of apps (the app keeps zoomed
// windows out from under it if it wants to). A full-screen app is one whose
// window in front covers the screen; a Space of its own (native full screen)
// has no bar on it unless hideForFullScreen is off.

// Whether the window in front on `s` -- the first of an app's ordinary level, not ours -- covers all of it.
// Bounds and owners are readable without the Screen Recording permission.
bool full_app_on(NSScreen* s)
{
    CFArrayRef list = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly |
                                                 kCGWindowListExcludeDesktopElements, kCGNullWindowID);
    if (!list)
        return false;
    const NSRect f  = s.frame;
    const CGRect sf = CGRectMake(f.origin.x, primary_height() - NSMaxY(f), f.size.width, f.size.height);
    const int    me = getpid();
    bool full = false;
    for (NSDictionary* d in (__bridge NSArray*)list)
    {
        if ([d[(__bridge id)kCGWindowLayer] intValue] != 0 || [d[(__bridge id)kCGWindowOwnerPID] intValue] == me)
            continue;
        CGRect b;
        if (!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)d[(__bridge id)kCGWindowBounds], &b))
            continue;
        const CGRect on = CGRectIntersection(b, sf);
        if (on.size.width < 2 || on.size.height < 2)
            continue;
        full = CGRectContainsRect(b, sf);
        break;
    }
    CFRelease(list);
    return full;
}

bool CocoaChild::dock(int edge, int thickness, bool hide_for_full, const std::string& screen, int& x, int& y,
                      int& ww, int& hh, bool& full_app)
{
    if (!bar || edge < 0 || edge > 3)
        return false;
    bar_stale = false;
    NSScreen* on = nil;
    for (NSScreen* each in NSScreen.screens)
        if (screen_name(each) == screen)
        {
            on = each;
            break;
        }
    if (!on)
        on = w.screen ?: NSScreen.mainScreen;
    if (!on)
        return false;
    // The whole edge, under the menu bar: the Dock is the one thing a bar may lie over.
    const NSRect  f   = on.frame;
    const CGFloat top = std::min(NSMaxY(f), NSMaxY(on.visibleFrame));
    const CGFloat t   = (CGFloat)thickness;
    NSRect r;
    switch (edge)
    {
    case 0:  r = NSMakeRect(f.origin.x, f.origin.y, t, top - f.origin.y); break;            // left
    case 1:  r = NSMakeRect(f.origin.x, top - t, f.size.width, t); break;                     // top
    case 2:  r = NSMakeRect(NSMaxX(f) - t, f.origin.y, t, top - f.origin.y); break;         // right
    default: r = NSMakeRect(f.origin.x, f.origin.y, f.size.width, t); break;                  // bottom
    }
    bar_rect = r;
    if (!NSEqualRects(w.frame, r))
        [w setFrame:r display:YES];
    if (!NSEqualRects(w.frame, r))
        LOGI("appbar: docked at %.0f,%.0f %.0fx%.0f, but the window is at %.0f,%.0f %.0fx%.0f", r.origin.x,
             r.origin.y, r.size.width, r.size.height, w.frame.origin.x, w.frame.origin.y, w.frame.size.width,
             w.frame.size.height);
    NSWindowCollectionBehavior cb = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorStationary |
                                    NSWindowCollectionBehaviorIgnoresCycle;
    if (!hide_for_full)
        cb |= NSWindowCollectionBehaviorFullScreenAuxiliary;
    w.collectionBehavior = cb;
    full_app = full_app_on(on);
    const bool aside = hide_for_full && full_app;
    if (aside != bar_aside)
    {
        bar_aside = aside;
        if (aside)
            [w orderOut:nil];
        else if (bar_shown)
        {
            [w orderFront:nil];
            keep_docked();
        }
    }
    x  = (int)lround(r.origin.x);
    y  = (int)lround(primary_height() - NSMaxY(r));
    ww = (int)lround(r.size.width);
    hh = (int)lround(r.size.height);
    return true;
}

// A screen's visible frame without the strips its docked bars lie on: the
// work area a Mac has no notion of -- the room a menu opens in, kept off a
// bar as Windows keeps it off its taskbar (a bar's menus came down over it).
NSRect bars_off(NSScreen* s, NSRect v)
{
    for (CocoaChild* c : g_children)
    {
        if (!c->bar || !c->bar_shown || c->bar_aside || c->bar_rect.size.width <= 0)
            continue;
        const NSRect b = c->bar_rect;
        if (!NSIntersectsRect(b, s.frame))
            continue;
        const bool across = b.size.width >= b.size.height;   // along the top or the bottom
        if (across && NSMidY(b) < NSMidY(v))
        {
            const CGFloat top = NSMaxY(b);
            if (top > v.origin.y)
                v.size.height -= top - v.origin.y, v.origin.y = top;
        }
        else if (across)
            v.size.height = std::min(v.size.height, b.origin.y - v.origin.y);
        else if (NSMidX(b) < NSMidX(v))
        {
            const CGFloat right = NSMaxX(b);
            if (right > v.origin.x)
                v.size.width -= right - v.origin.x, v.origin.x = right;
        }
        else
            v.size.width = std::min(v.size.width, b.origin.x - v.origin.x);
    }
    return v;
}

bool only_bar_popups()
{
    for (CocoaChild* c : g_children)
        if (c->popup && c->owner && ![c->owner isKindOfClass:DilBarPanel.class] &&
            ![c->owner isKindOfClass:DilPopupPanel.class])
            return false;
    return true;
}

void keep_bar_docked(NSWindow* w)
{
    for (CocoaChild* c : g_children)
        if (c->bar && c->w == w)
            c->keep_docked();
}

// The screens, the Space or the app in front changed: every bar is docked again at its next frame.
void bars_stale()
{
    for (CocoaChild* c : g_children)
        if (c->bar)
        {
            c->bar_stale = true;
            notify_dirty(&c->win);
        }
}

void install_bar_watch()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    NSNotificationCenter* wc = NSWorkspace.sharedWorkspace.notificationCenter;
    for (NSNotificationName n in @[ NSWorkspaceActiveSpaceDidChangeNotification,
                                     NSWorkspaceDidActivateApplicationNotification,
                                     NSWorkspaceDidTerminateApplicationNotification ])
        [wc addObserverForName:n object:nil queue:nil usingBlock:^(NSNotification*) { bars_stale(); }];
    [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification
                                                    object:nil
                                                     queue:nil
                                                usingBlock:^(NSNotification*) { bars_stale(); }];
}

// Menus open in windows of their own close as a native menu does when the
// user goes elsewhere: a press in another app's window, or another app made
// the active one (⌘Tab, the Dock). applicationDidResignActive covers an app
// that was active -- but a non-activating panel (an AppBarWindow) opens its
// menus while another app stays active, and nothing told this one of a click
// beside them: they stayed open over everything. A global monitor hears
// other apps' presses (mouse events need no permission); this app's own are
// its windows' to judge.
//
// (Scripted tests: injected clicks can leave the window server believing a
// button is held -- every click after that went astray, which looked like
// this monitor's doing for a while; 2026-12-03.)

void install_popup_watch()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    [NSEvent addGlobalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown |
                                                   NSEventMaskOtherMouseDown
                                           handler:^(NSEvent*) {
                                               dhost::dismiss_popup_windows();
                                               loop::request();
                                           }];
    // This app's own title bars: a press there reaches no view of ours, so no frame sees it (Windows'
    // WM_NCLBUTTONDOWN). One on a view is the frame's to judge.
    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown |
                                                  NSEventMaskOtherMouseDown
                                          handler:^NSEvent*(NSEvent* e) {
                                              NSView* frame = e.window.contentView.superview;
                                              id      del   = e.window.delegate;
                                              if (frame && [del isKindOfClass:DilWindowDelegate.class] &&
                                                  !((DilWindowDelegate*)del)->view->st.popup)
                                              {
                                                  NSView* at = [frame hitTest:e.locationInWindow];
                                                  if (![at isKindOfClass:DilView.class])
                                                  {
                                                      dhost::dismiss_popup_windows();
                                                      loop::request();
                                                  }
                                              }
                                              return e;
                                          }];
    [NSWorkspace.sharedWorkspace.notificationCenter
        addObserverForName:NSWorkspaceDidActivateApplicationNotification
                    object:nil
                     queue:nil
                usingBlock:^(NSNotification* n) {
                    NSRunningApplication* app = n.userInfo[NSWorkspaceApplicationKey];
                    if (app.processIdentifier == NSProcessInfo.processInfo.processIdentifier)
                        return;
                    dhost::dismiss_popup_windows();
                    loop::request();
                }];
}

void install_screens()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    read_screens();
    dil::screen::set_window_screen_hooks(&screen_of_window, &move_window_to_screen);
    NSNotificationCenter* nc = NSNotificationCenter.defaultCenter;
    [nc addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:nil
                usingBlock:^(NSNotification*) {
                    read_screens();
                    dil::screen::window_screen_changed();
                    loop::request();
                }];
    [nc addObserverForName:NSWindowDidChangeScreenNotification object:nil queue:nil
                usingBlock:^(NSNotification*) {
                    dil::screen::window_screen_changed();
                    loop::request();
                }];
}

class CocoaDisplay final : public Display
{
public:
    DilWindow*         w = nil;
    DilView*           view = nil;
    DilWindowDelegate* del = nil;
    Window             win;
    Surface            surface = Surface::GL;
    IOPMAssertionID    awake = 0;
    uint64_t           last_tick = 0;
    bool               tick_wait = false;
    bool               early     = false;   // the last frame was drawn for input, ahead of its tick

    ~CocoaDisplay() override
    {
        set_keep_awake(false);
        // The view outlives this display (it is autoreleased, and goes in main's pool): it must
        // not write into `win` any more, and its context lets go of it first. Without this an
        // app that quit with a Window open crashed in main's pool one run in ten or so (rdil's
        // R12 found it, 2026-12-11).
        if (view)
        {
            view->st.win = nullptr;
            if (view->st.gl)
            {
                [view->st.gl clearDrawable];
                view->st.gl = nil;
            }
        }
        if (w)
        {
            w.delegate = nil;
            [w orderOut:nil];
        }
        if (g_display == this)
            g_display = nullptr;
    }

    bool open(const WindowSpec& spec) override
    {
        surface = spec.surface;
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
        if (spec.transparent_titlebar)
            style |= NSWindowStyleMaskFullSizeContentView;
        NSRect content = NSMakeRect(0, 0, spec.width, spec.height);
        w = [[DilWindow alloc] initWithContentRect:content styleMask:style backing:NSBackingStoreBuffered defer:NO];
        if (!w)
        {
            LOGE("no window");
            return false;
        }
        w.releasedWhenClosed = NO;
        w.title = ns(spec.title);
        w.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
        w.acceptsMouseMovedEvents = YES;
        w.tabbingMode = NSWindowTabbingModeDisallowed;
        if (spec.transparent_titlebar)
        {
            w.titlebarAppearsTransparent = YES;
            w.titleVisibility = NSWindowTitleHidden;
        }
        if (spec.min_w > 0 && spec.min_h > 0)
            w.contentMinSize = NSMakeSize(spec.min_w, spec.min_h);
        if (spec.placed)
        {
            NSRect f = NSMakeRect(spec.x, primary_height() - spec.y - spec.height, spec.width, spec.height);
            [w setFrame:[w frameRectForContentRect:f] display:NO];
        }
        else
            [w center];

        view = make_view(&win, surface, true, false);
        w.contentView = view;
        [w makeFirstResponder:view];
        del = [[DilWindowDelegate alloc] init];
        del->win = &win;
        del->view = view;
        del->main = YES;
        w.delegate = del;

        if (surface == Surface::GL)
        {
            view->st.gl = make_gl(view);
            if (!view->st.gl)
            {
                LOGE("no OpenGL 4.1 core context");
                return false;
            }
            g_share_gl = view->st.gl;
            [view->st.gl makeCurrentContext];
        }
        else
        {
            (void)view.layer;   // makeBackingLayer: the CAMetalLayer
            if (!view->st.metal)
            {
                LOGE("no CAMetalLayer");
                return false;
            }
        }
        g_main_window = w;
        install_screens();
        update_size(view);
        if (spec.maximised)
            [w zoom:nil];
        if (spec.fullscreen)
            [w toggleFullScreen:nil];
        win.active = false;
        return true;
    }

    Window& window() override { return win; }

    void set_title(const std::string& t) override { w.title = ns(t); }
    void set_fullscreen(bool on) override
    {
        if (fullscreen() != on)
            [w toggleFullScreen:nil];
    }
    bool fullscreen() override { return (w.styleMask & NSWindowStyleMaskFullScreen) != 0; }
    void set_maximised(bool on) override
    {
        if ((bool)w.zoomed != on)
            [w zoom:nil];
    }
    void minimise() override { [w miniaturize:nil]; }
    void show() override
    {
        [w makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
    }
    void close() override { [w orderOut:nil]; }

    bool content_frame(int& x, int& y, int& cw, int& ch) override
    {
        if (fullscreen())
            return false;
        const NSRect f = [w contentRectForFrameRect:w.frame];
        x  = (int)lround(f.origin.x);
        y  = (int)lround(primary_height() - f.origin.y - f.size.height);
        cw = (int)lround(f.size.width);
        ch = (int)lround(f.size.height);
        return true;
    }

    bool on_a_screen(int x, int y, int cw, int ch) override
    {
        // Enough of its title bar on a screen's visible frame to grab it again.
        const NSRect bar = NSMakeRect(x, primary_height() - y, std::max(cw, 1), 24);
        for (NSScreen* s in NSScreen.screens)
        {
            const NSRect i = NSIntersectionRect(s.visibleFrame, bar);
            if (i.size.width >= 80 || (ch > 0 && i.size.width >= cw * 0.5))
                return true;
        }
        return false;
    }

    bool make_current() override
    {
        if (!view->st.gl)
            return view->st.metal != nil;
        gl_begin(view);
        return true;
    }
    bool swap() override
    {
        if (view->st.gl)
            [view->st.gl flushBuffer];
        return true;
    }
    void* gl_proc(const char* name) override
    {
        static void* lib = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY | RTLD_LOCAL);
        return lib ? dlsym(lib, name) : nullptr;
    }
    void* metal_layer() override { return (__bridge void*)view->st.metal; }
    void* metal_device() override { return (__bridge void*)view->st.metal.device; }
    void* metal_layer_of(Child& c) override { return (__bridge void*)static_cast<CocoaChild&>(c).view->st.metal; }

    bool can_draw() override
    {
        // Animating: one frame per display-link tick. A frame for anything else (input, a resize) never waits, and
        // nothing waits for a tick from a link that has stopped: the next would never come.
        if (g_resize_frame || !tick_wait || !g_link_on.load())
            return true;
        return loop::ticks() != last_tick;
    }
    bool can_draw_for_input() override
    {
        // Input does not wait for the tick: one frame ahead of it, no more (Wayland's, 2026-12-13).
        return can_draw() || !early;
    }
    void drawn() override
    {
        // Drawn before the tick the last frame waited for: an input frame, ahead of the display.
        early     = tick_wait && g_link_on.load() && loop::ticks() == last_tick;
        last_tick = loop::ticks();
        tick_wait = g_link_on.load();
    }

    void set_keep_awake(bool on) override
    {
        if (on && !awake)
            IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn,
                                        CFSTR("DIL app"), &awake);
        else if (!on && awake)
        {
            IOPMAssertionRelease(awake);
            awake = 0;
        }
    }

    std::string clipboard_text() override { return clipboard_get(); }
    void set_clipboard_text(const std::string& t) override { clipboard_set(t); }

    void set_dark_titlebar(bool dark) override
    {
        w.appearance = [NSAppearance appearanceNamed:dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
    }

    // The content's min and max size; a window outside them (not full screen, not zoomed) is resized
    // into them keeping its top-left corner, since AppKit only stops the user's drags at them.
    // (Not yet compiled or run on macOS.)
    void set_size_limits(int min_w, int min_h, int max_w, int max_h) override
    {
        if (!w)
            return;
        const CGFloat lo_w = (CGFloat)std::max(1, min_w), lo_h = (CGFloat)std::max(1, min_h);
        const CGFloat hi_w = max_w > 0 ? (CGFloat)std::max(max_w, min_w) : CGFLOAT_MAX;
        const CGFloat hi_h = max_h > 0 ? (CGFloat)std::max(max_h, min_h) : CGFLOAT_MAX;
        w.contentMinSize = NSMakeSize(lo_w, lo_h);
        w.contentMaxSize = NSMakeSize(hi_w, hi_h);
        if (fullscreen() || w.zoomed)
            return;
        NSRect cr = [w contentRectForFrameRect:w.frame];
        const CGFloat nw = std::min(std::max(cr.size.width, lo_w), hi_w);
        const CGFloat nh = std::min(std::max(cr.size.height, lo_h), hi_h);
        if (nw == cr.size.width && nh == cr.size.height)
            return;
        cr.origin.y += cr.size.height - nh;   // AppKit's origin is the bottom-left
        cr.size = NSMakeSize(nw, nh);
        [w setFrame:[w frameRectForContentRect:cr] display:YES];
    }

    void* ns_window() override { return (__bridge void*)w; }
    void* ns_view() override { return (__bridge void*)view; }

    // ---- Windowing ----------------------------------------------------------
    std::unique_ptr<Child> create_child(const ChildSpec& spec) override
    {
        std::unique_ptr<CocoaChild> c(new CocoaChild());
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable;
        if (!spec.dialog && !spec.tool)
            style |= NSWindowStyleMaskMiniaturizable;
        if (spec.frameless)
            style = NSWindowStyleMaskBorderless | NSWindowStyleMaskResizable;
        NSRect content = NSMakeRect(0, 0, spec.width, spec.height);
        if (spec.appbar)
        {
            // Docked by dock(); on every Space, out of Exposé and the window cycle, over the windows of apps
            // (and their floating panels) but under menus.
            DilBarPanel* p = [[DilBarPanel alloc] initWithContentRect:content
                                                            styleMask:NSWindowStyleMaskBorderless |
                                                                      NSWindowStyleMaskNonactivatingPanel
                                                              backing:NSBackingStoreBuffered
                                                                defer:NO];
            p.dilTakesFocus          = spec.appbar_takes_focus;
            p.floatingPanel          = YES;
            p.hidesOnDeactivate      = NO;
            p.becomesKeyOnlyIfNeeded = YES;
            p.worksWhenModal         = YES;
            p.hasShadow              = NO;
            p.level                  = NSStatusWindowLevel;
            p.collectionBehavior     = NSWindowCollectionBehaviorCanJoinAllSpaces |
                                   NSWindowCollectionBehaviorStationary | NSWindowCollectionBehaviorIgnoresCycle;
            c->w   = p;
            c->bar = true;
            install_bar_watch();
        }
        else
            c->w = [[DilWindow alloc] initWithContentRect:content styleMask:style backing:NSBackingStoreBuffered
                                                    defer:NO];
        c->w.releasedWhenClosed = NO;
        c->w.title = ns(spec.title);
        c->w.acceptsMouseMovedEvents = YES;
        c->w.tabbingMode = NSWindowTabbingModeDisallowed;
        if (spec.stay_on_top && !spec.appbar)
            c->w.level = NSFloatingWindowLevel;
        if (!spec.independent && !spec.appbar)
            c->above = owner_window(spec.owner);
        if (spec.placed)
        {
            NSRect f = NSMakeRect(spec.x, primary_height() - spec.y - spec.height, spec.width, spec.height);
            [c->w setFrame:[c->w frameRectForContentRect:f] display:NO];
        }
        else if (spec.independent)
            [c->w center];
        else
        {
            // Centred over the window it belongs to (a Window's, or the main one), kept on that one's screen.
            NSWindow* o   = owner_window(spec.owner);
            NSRect    of  = o.frame;
            NSRect    f   = c->w.frame;
            f.origin.x    = of.origin.x + (of.size.width - f.size.width) / 2.0;
            f.origin.y    = of.origin.y + (of.size.height - f.size.height) / 2.0;
            if (NSScreen* s = o.screen ?: NSScreen.mainScreen)
            {
                const NSRect v = s.visibleFrame;
                f.origin.x = std::max(v.origin.x, std::min(f.origin.x, NSMaxX(v) - f.size.width));
                f.origin.y = std::max(v.origin.y, std::min(f.origin.y, NSMaxY(v) - f.size.height));
            }
            [c->w setFrame:f display:NO];
        }
        c->view = make_view(&c->win, surface, false, false);
        c->w.contentView = c->view;
        c->del = [[DilWindowDelegate alloc] init];
        c->del->win = &c->win;
        note_position(&c->win, c->w);
        c->del->view = c->view;
        c->w.delegate = c->del;
        if (surface == Surface::GL && !(c->view->st.gl = make_gl(c->view)))
            return nullptr;
        update_size(c->view);
        return std::unique_ptr<Child>(c.release());
    }

    bool popups() override { return true; }
    // A popup's window is the popup's size, no see-through room round it for
    // a shadow of DIL's: AppKit draws the window's shadow. The room was part
    // of the window, so a click on it -- on a bar beside its open menu, or as
    // the pointer came onto a menu opened under it -- went to the popup and
    // was lost (2026-12-03).
    bool popups_see_through() override { return false; }

    NSWindow* owner_window(Child* owner)
    {
        return owner ? (NSWindow*)static_cast<CocoaChild*>(owner)->w : (NSWindow*)w;
    }

    // A popup's frame (owner's pixels) -> the screen, in points.
    NSRect popup_rect(const host::PopupSpec& spec)
    {
        NSWindow* o = owner_window(spec.owner);
        NSView* ov = o.contentView;
        const CGFloat s = o.backingScaleFactor > 0 ? o.backingScaleFactor : 1.0;
        NSRect r = NSMakeRect(spec.frame.x / s, spec.frame.y / s, spec.frame.w / s, spec.frame.h / s);
        r = [ov convertRect:r toView:nil];   // flipped view -> window (bottom-left) coordinates
        return [o convertRectToScreen:r];
    }

    void set_popup_content(CocoaChild& c, const host::PopupSpec& spec)
    {
        c.view->st.pad = spec.pad;
        c.view->st.passive = spec.passive;
        c.view->st.content = dil::Rect{ spec.pad, spec.pad, spec.frame.w - 2.0f * spec.pad, spec.frame.h - 2.0f * spec.pad };
    }

    std::unique_ptr<Child> create_popup(const host::PopupSpec& spec) override
    {
        install_popup_watch();
        std::unique_ptr<CocoaChild> c(new CocoaChild());
        c->popup = true;
        const NSRect r = popup_rect(spec);
        DilPopupPanel* pw = [[DilPopupPanel alloc] initWithContentRect:r
                                                             styleMask:NSWindowStyleMaskBorderless |
                                                                       NSWindowStyleMaskNonactivatingPanel
                                                               backing:NSBackingStoreBuffered
                                                                 defer:NO];
        pw.hidesOnDeactivate      = NO;
        pw.becomesKeyOnlyIfNeeded = YES;
        pw.floatingPanel          = NO;
        c->w = pw;
        c->w.releasedWhenClosed = NO;
        c->w.opaque = NO;
        c->w.backgroundColor = NSColor.clearColor;
        c->w.hasShadow = YES;   // AppKit's, round what is drawn (popups_see_through)
        c->w.acceptsMouseMovedEvents = YES;
        c->w.ignoresMouseEvents = spec.passive;
        c->w.level = NSPopUpMenuWindowLevel;
        c->view = make_view(&c->win, surface, false, true);
        set_popup_content(*c, spec);
        c->w.contentView = c->view;
        if (surface == Surface::GL && !(c->view->st.gl = make_gl(c->view)))
            return nullptr;
        if (c->view->st.metal)
            c->view->st.metal.opaque = NO;
        c->owner = owner_window(spec.owner);
        [c->owner addChildWindow:c->w ordered:NSWindowAbove];
        if (getenv("DIL_LOG_WINDOWS"))
            LOGI("popup window %.0fx%.0f pt at %.0f,%.0f (screen), a child of \"%s\"", r.size.width, r.size.height,
                 r.origin.x, r.origin.y, c->owner.title.UTF8String ?: "");
        update_size(c->view);
        c->win.active = false;
        return std::unique_ptr<Child>(c.release());
    }

    void place_popup(Child& ch, const host::PopupSpec& spec) override
    {
        CocoaChild& c = static_cast<CocoaChild&>(ch);
        set_popup_content(c, spec);
        const NSRect r = popup_rect(spec);
        const NSRect f = c.w.frame;
        if (fabs(f.origin.x - r.origin.x) > 0.25 || fabs(f.origin.y - r.origin.y) > 0.25 ||
            fabs(f.size.width - r.size.width) > 0.25 || fabs(f.size.height - r.size.height) > 0.25)
            [c.w setFrame:r display:NO];
    }

    bool work_area(Child* owner, const dil::Rect* at, dil::Rect& out) override
    {
        NSWindow* o = owner_window(owner);
        NSScreen* s = o.screen ?: NSScreen.mainScreen;
        const CGFloat k = o.backingScaleFactor > 0 ? o.backingScaleFactor : 1.0;
        if (at && o)
        {
            // The screen `at` covers most of: the way below, backwards.
            NSRect r = NSMakeRect(at->x / k, at->y / k, std::max(at->w, 1.0f) / k, std::max(at->h, 1.0f) / k);
            r = [o convertRectToScreen:[o.contentView convertRect:r toView:nil]];
            CGFloat best = 0;
            for (NSScreen* each in NSScreen.screens)
            {
                const NSRect in = NSIntersectionRect(r, each.frame);
                if (in.size.width * in.size.height > best)
                {
                    best = in.size.width * in.size.height;
                    s    = each;
                }
            }
        }
        if (!s)
            return false;
        NSRect vf = bars_off(s, s.visibleFrame);
        vf = [o convertRectFromScreen:vf];
        vf = [o.contentView convertRect:vf fromView:nil];
        out = dil::Rect{ (float)(vf.origin.x * k), (float)(vf.origin.y * k), (float)(vf.size.width * k),
                         (float)(vf.size.height * k) };
        return true;
    }
};

void dirty_all() { loop::request(); }

} // namespace

Display* current_display() { return g_display; }

std::unique_ptr<Display> create_display()
{
    CocoaDisplay* d = new CocoaDisplay();
    g_display = d;
    return std::unique_ptr<Display>(d);
}

//-----------------------------------------------------------------------------
// Clipboard, URLs
//-----------------------------------------------------------------------------

std::string clipboard_get()
{
    NSString* s = [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString];
    return utf8(s);
}

void clipboard_set(const std::string& text)
{
    NSPasteboard* pb = NSPasteboard.generalPasteboard;
    [pb clearContents];
    [pb setString:ns(text) forType:NSPasteboardTypeString];
}

bool open_url(const char* url)
{
    if (!url || !*url)
        return false;
    NSString* s = [NSString stringWithUTF8String:url];
    NSURL* u = [NSURL URLWithString:s];
    if (!u || !u.scheme)
        u = [NSURL fileURLWithPath:s];
    return u && [NSWorkspace.sharedWorkspace openURL:u];
}

//-----------------------------------------------------------------------------
// The pointer's shape
//-----------------------------------------------------------------------------

namespace {
int g_cursor = -1;   // the shape last set: NSCursor's is set only when it changes
} // namespace

void show_cursor(int dil_shape)
{
    if (dil_shape == g_cursor)
        return;
    if (g_cursor == 10)
        [NSCursor unhide];
    g_cursor = dil_shape;
    NSCursor* c;
    switch (dil_shape)
    {
    case 2:  c = NSCursor.crosshairCursor; break;
    case 4:  c = NSCursor.IBeamCursor; break;
    case 5:
    case 11: c = NSCursor.resizeUpDownCursor; break;
    case 6:
    case 12: c = NSCursor.resizeLeftRightCursor; break;
    case 7:    // SizeBDiagCursor: the arrows a window's top right and bottom left corners show
    case 8:    // SizeFDiagCursor: its top left and bottom right
        // macOS 15's; before it AppKit has no public cursor for a diagonal, and the arrow stays.
        c = NSCursor.arrowCursor;
#if defined(__MAC_15_0) && __MAC_OS_X_VERSION_MAX_ALLOWED >= __MAC_15_0
        if (@available(macOS 15.0, *))
            c = [NSCursor frameResizeCursorFromPosition:(dil_shape == 7 ? NSCursorFrameResizePositionTopRight
                                                                        : NSCursorFrameResizePositionTopLeft)
                                           inDirections:NSCursorFrameResizeDirectionsAll];
#endif
        break;
    case 13: c = NSCursor.pointingHandCursor; break;
    case 14: c = NSCursor.operationNotAllowedCursor; break;
    case 17: c = NSCursor.openHandCursor; break;
    case 9:
    case 18: c = NSCursor.closedHandCursor; break;
    case 19: c = NSCursor.dragCopyCursor; break;
    case 21: c = NSCursor.dragLinkCursor; break;
    case 10: [NSCursor hide]; return;   // Dil.BlankCursor
    default: c = NSCursor.arrowCursor; break;
    }
    [c set];
}

//-----------------------------------------------------------------------------
// The input method
//-----------------------------------------------------------------------------

namespace {

DilView* key_view()
{
    NSWindow* k = NSApp.keyWindow;
    if ([k.contentView isKindOfClass:[DilView class]])
        return (DilView*)k.contentView;
    return g_display ? g_display->view : nil;
}

} // namespace

void install_ime_hooks()
{
    dil::desktop::ImeHooks h;
    h.show = [](dil::TextInput& e) {
        g_ime_target = &e;
        if (DilView* v = key_view())
            [v.inputContext activate];
    };
    h.hide = [](dil::TextInput& e) {
        if (g_ime_target != &e)
            return;
        // Composition ends with the focus: what was being composed is dropped.
        e.set_preedit(std::u32string());
        if (DilView* v = key_view())
        {
            v->marked = nil;
            [v.inputContext discardMarkedText];
            [v.inputContext invalidateCharacterCoordinates];
        }
        g_ime_target = nullptr;
    };
    h.poll = [](dil::TextInput& e) {
        if (g_ime_target != &e)
            return;
        if (DilView* v = key_view())
            [v.inputContext invalidateCharacterCoordinates];
    };
    dil::desktop::set_ime_hooks(h);
}

//-----------------------------------------------------------------------------
// The system's look
//-----------------------------------------------------------------------------

Appearance appearance()
{
    Appearance a;
    NSAppearance* ap = NSApp.effectiveAppearance;
    NSAppearanceName best = [ap bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
    a.dark = [best isEqualToString:NSAppearanceNameDarkAqua];
    __block NSColor* accent = nil;
    [ap performAsCurrentDrawingAppearance:^{
        accent = [NSColor.controlAccentColor colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
    }];
    if (accent)
    {
        const unsigned r = (unsigned)lround(accent.redComponent * 255.0);
        const unsigned g = (unsigned)lround(accent.greenComponent * 255.0);
        const unsigned b = (unsigned)lround(accent.blueComponent * 255.0);
        a.accent = 0xFF000000u | (b << 16) | (g << 8) | r;
    }
    NSString* fmt = [NSDateFormatter dateFormatFromTemplate:@"j" options:0 locale:NSLocale.currentLocale];
    a.clock_24h = fmt && [fmt rangeOfString:@"a"].location == NSNotFound;
    a.reduce_motion = NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion;
    a.high_contrast = NSWorkspace.sharedWorkspace.accessibilityDisplayShouldIncreaseContrast;
    return a;
}

} // namespace mac
} // namespace desktop
} // namespace dil

//=============================================================================
// The application and its menus
//=============================================================================

@interface DilAppDelegate : NSObject <NSApplicationDelegate>
@end

@interface DilMenuTarget : NSObject <NSMenuItemValidation>
@end

namespace dil {
namespace desktop {
namespace mac {
namespace {

DilAppDelegate* g_app_delegate = nil;
DilMenuTarget*  g_menu_target  = nil;
NSMenu*         g_main_menu    = nil;
NSInteger       g_app_menus_at = 2;     // after the app menu and Edit
NSInteger       g_app_menus_n  = 0;
bool            g_quitting     = false;
bool            g_quit_waits   = false;   // applicationShouldTerminate answered "later": quit_answer() ends it

// The DIL spelling of a shortcut ("Ctrl+Shift+Z") -> a key equivalent and its modifier mask (Ctrl is ⌘).
bool parse_shortcut(const std::string& s, NSString*__autoreleasing* key, NSEventModifierFlags* mask)
{
    *mask = 0;
    std::string rest = s, part;
    std::string last;
    size_t at = 0;
    while (at <= rest.size())
    {
        const size_t plus = rest.find('+', at + (at < rest.size() && rest[at] == '+' ? 1 : 0));
        part = rest.substr(at, plus == std::string::npos ? std::string::npos : plus - at);
        at = plus == std::string::npos ? rest.size() + 1 : plus + 1;
        if (part == "Ctrl")       *mask |= NSEventModifierFlagCommand;
        else if (part == "Meta")  *mask |= NSEventModifierFlagControl;
        else if (part == "Shift") *mask |= NSEventModifierFlagShift;
        else if (part == "Alt")   *mask |= NSEventModifierFlagOption;
        else last = part;
    }
    if (last.empty())
        return false;
    unichar c = 0;
    if (last.size() == 1)
        c = (unichar)tolower((unsigned char)last[0]);
    else if (last.size() >= 2 && last[0] == 'F' && isdigit((unsigned char)last[1]))
        c = (unichar)(NSF1FunctionKey + atoi(last.c_str() + 1) - 1);
    else if (last == "Left")   c = NSLeftArrowFunctionKey;
    else if (last == "Right")  c = NSRightArrowFunctionKey;
    else if (last == "Up")     c = NSUpArrowFunctionKey;
    else if (last == "Down")   c = NSDownArrowFunctionKey;
    else if (last == "Del" || last == "Delete") c = NSDeleteCharacter;
    else if (last == "Backspace") c = NSBackspaceCharacter;
    else if (last == "Return" || last == "Enter") c = '\r';
    else if (last == "Esc" || last == "Escape") c = 0x1b;
    else if (last == "Space")  c = ' ';
    else if (last == "Tab")    c = '\t';
    else if (last == "Home")   c = NSHomeFunctionKey;
    else if (last == "End")    c = NSEndFunctionKey;
    else if (last == "PgUp")   c = NSPageUpFunctionKey;
    else if (last == "PgDown") c = NSPageDownFunctionKey;
    else
        return false;
    *key = [NSString stringWithCharacters:&c length:1];
    return true;
}

NSMenuItem* item(NSString* title, SEL action, NSString* key, NSEventModifierFlags mods = NSEventModifierFlagCommand)
{
    NSMenuItem* i = [[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:key];
    i.keyEquivalentModifierMask = mods;
    return i;
}

NSMenu* build_menu(const std::vector<MenuItem>& items, NSString* title)
{
    NSMenu* m = [[NSMenu alloc] initWithTitle:title];
    m.autoenablesItems = NO;
    for (const MenuItem& it : items)
    {
        if (it.separator)
        {
            [m addItem:NSMenuItem.separatorItem];
            continue;
        }
        NSString* key = @"";
        NSEventModifierFlags mask = 0;
        const bool has_key = !it.shortcut.empty() && parse_shortcut(it.shortcut, &key, &mask);
        NSMenuItem* mi = [[NSMenuItem alloc] initWithTitle:ns(it.title)
                                                    action:it.children.empty() ? @selector(appItem:) : nil
                                             keyEquivalent:has_key ? key : @""];
        if (has_key)
            mi.keyEquivalentModifierMask = mask;
        mi.tag = it.id;
        mi.target = g_menu_target;
        mi.enabled = it.enabled;
        if (it.checkable)
            mi.state = it.checked ? NSControlStateValueOn : NSControlStateValueOff;
        if (!it.children.empty())
            mi.submenu = build_menu(it.children, ns(it.title));
        [m addItem:mi];
    }
    return m;
}

// The Edit menu's commands, routed to the focused DIL field (decision 10).
dil::TextInput* edit_target() { return g_ime_target; }

} // namespace
} // namespace mac
} // namespace desktop
} // namespace dil

@implementation DilAppDelegate

- (void)applicationWillFinishLaunching:(NSNotification*)n { (void)n; }

- (void)applicationDidFinishLaunching:(NSNotification*)n
{
    (void)n;
    // The system's look, followed live (decision 14).
    [NSApp addObserver:self forKeyPath:@"effectiveAppearance" options:0 context:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookChanged:)
                                               name:NSSystemColorsDidChangeNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookChanged:)
                                               name:NSCurrentLocaleDidChangeNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookChanged:)
                                               name:NSSystemClockDidChangeNotification object:nil];
    [NSDistributedNotificationCenter.defaultCenter addObserver:self selector:@selector(lookChanged:)
                                                          name:@"AppleColorPreferencesChangedNotification" object:nil];
    [NSDistributedNotificationCenter.defaultCenter addObserver:self selector:@selector(lookChanged:)
                                                          name:@"AppleInterfaceThemeChangedNotification" object:nil];
}

- (void)observeValueForKeyPath:(NSString*)p ofObject:(id)o change:(NSDictionary*)c context:(void*)x
{
    (void)p; (void)o; (void)c; (void)x;
    [self lookChanged:nil];
}

- (void)lookChanged:(NSNotification*)n
{
    (void)n;
    if (mac::g_cb.appearance)
        mac::g_cb.appearance();
    mac::loop::request();
}

- (void)application:(NSApplication*)app openURLs:(NSArray<NSURL*>*)urls
{
    (void)app;
    std::vector<std::string> paths;
    for (NSURL* u in urls)
        if (u.isFileURL)
            paths.push_back(mac::utf8(u.path));
        else if (mac::g_cb.open_url)
            mac::g_cb.open_url(mac::utf8(u.absoluteString));
    if (mac::g_cb.open_files && !paths.empty())
        mac::g_cb.open_files(paths);
    mac::loop::request();
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)app
{
    (void)app;
    if (mac::g_quitting)
        return NSTerminateNow;
    if (mac::g_quit_waits)
        return NSTerminateLater;   // (asked again while the windows are)
    // The app's own windows first, each as its close button asks: one may refuse (work not saved, jobs
    // running). "Later" keeps a logout and an AppleScript `quit` waiting for quit_answer().
    if (mac::g_cb.quit_asks && mac::g_cb.quit_asks())
    {
        mac::g_quit_waits = true;
        return NSTerminateLater;
    }
    if (mac::g_cb.should_quit && !mac::g_cb.should_quit())
        return NSTerminateCancel;
    // The host has saved what it keeps (should_quit); Cocoa ends the process. Answering "now" -- not cancelling
    // and returning from main -- is what lets a logout or an AppleScript `quit` see the app go willingly.
    mac::g_quitting = true;
    return NSTerminateNow;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)app { (void)app; return NO; }
- (BOOL)applicationSupportsSecureRestorableState:(NSApplication*)app { (void)app; return YES; }

- (void)applicationDidBecomeActive:(NSNotification*)n { (void)n; if (mac::g_cb.active) mac::g_cb.active(true); mac::loop::request(); }
- (void)applicationDidResignActive:(NSNotification*)n
{
    (void)n;
    // Menus of a bar (a non-activating panel) are up while the app is not
    // active anyway: its resigning is no reason to close them -- a right
    // click on a bar opened its menu as the app's own window (an apps menu)
    // closed, the app resigned, and the new menu went with it (2026-12-03).
    // A press elsewhere and another app made active close them
    // (install_popup_watch).
    if (!mac::only_bar_popups())
        dhost::dismiss_popup_windows();
    if (mac::g_cb.active)
        mac::g_cb.active(false);
    mac::loop::request();
}
- (void)applicationDidHide:(NSNotification*)n { (void)n; if (mac::g_cb.hidden) mac::g_cb.hidden(true); mac::loop::request(); }
- (void)applicationDidUnhide:(NSNotification*)n { (void)n; if (mac::g_cb.hidden) mac::g_cb.hidden(false); mac::loop::request(); }

// The Dock icon clicked with the window closed: show it again.
- (BOOL)applicationShouldHandleReopen:(NSApplication*)app hasVisibleWindows:(BOOL)visible
{
    (void)app;
    if (!visible && mac::g_display)
        mac::g_display->show();
    return YES;
}

@end

@implementation DilMenuTarget

- (void)appItem:(NSMenuItem*)i
{
    if (mac::g_cb.menu_item)
        mac::g_cb.menu_item((int)i.tag);
    mac::loop::request();
}

// The Edit menu: the focused field's own commands, as a key would reach it.
- (void)dilUndo:(id)s { (void)s; if (auto* e = mac::edit_target()) e->undo(); mac::loop::request(); }
- (void)dilRedo:(id)s { (void)s; if (auto* e = mac::edit_target()) e->redo(); mac::loop::request(); }
- (void)dilCut:(id)s { (void)s; if (auto* e = mac::edit_target()) e->cut(); mac::loop::request(); }
- (void)dilCopy:(id)s { (void)s; if (auto* e = mac::edit_target()) e->copy(); mac::loop::request(); }
- (void)dilPaste:(id)s { (void)s; if (auto* e = mac::edit_target()) e->paste(); mac::loop::request(); }
- (void)dilSelectAll:(id)s { (void)s; if (auto* e = mac::edit_target()) e->select_all(); mac::loop::request(); }

// With no field focused, ⌘C and the rest reach the screen as keys (a screen's own shortcut).
- (BOOL)validateMenuItem:(NSMenuItem*)i
{
    const SEL a = i.action;
    dil::TextInput* e = mac::edit_target();
    if (a == @selector(dilUndo:)) return e && e->can_undo();
    if (a == @selector(dilRedo:)) return e && e->can_redo();
    if (a == @selector(dilCut:) || a == @selector(dilCopy:))
        return e && e->selection_start() != e->selection_end();
    if (a == @selector(dilPaste:)) return e && e->can_paste();
    if (a == @selector(dilSelectAll:)) return e != nullptr;
    return i.enabled;
}

- (void)toggleFullScreenItem:(id)s
{
    (void)s;
    if (NSWindow* k = NSApp.keyWindow)
        [k toggleFullScreen:nil];
}

- (void)closeKeyWindow:(id)s
{
    (void)s;
    if (NSWindow* k = NSApp.keyWindow)
        [k performClose:nil];
}

@end

namespace dil {
namespace desktop {
namespace mac {

void start_application(const std::string& app_name, const AppCallbacks& cb, bool regular)
{
    g_cb = cb;
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:regular ? NSApplicationActivationPolicyRegular : NSApplicationActivationPolicyAccessory];
    g_app_delegate = [[DilAppDelegate alloc] init];
    g_menu_target  = [[DilMenuTarget alloc] init];
    NSApp.delegate = g_app_delegate;

    NSString* name = ns(app_name);
    g_main_menu = [[NSMenu alloc] init];

    // The application menu.
    NSMenuItem* app_item = [[NSMenuItem alloc] init];
    NSMenu* app_menu = [[NSMenu alloc] initWithTitle:name];
    [app_menu addItem:item([@"About " stringByAppendingString:name], @selector(orderFrontStandardAboutPanel:), @"")];
    [app_menu addItem:NSMenuItem.separatorItem];
    NSMenuItem* services = item(@"Services", nil, @"");
    services.submenu = [[NSMenu alloc] initWithTitle:@"Services"];
    NSApp.servicesMenu = services.submenu;
    [app_menu addItem:services];
    [app_menu addItem:NSMenuItem.separatorItem];
    [app_menu addItem:item([@"Hide " stringByAppendingString:name], @selector(hide:), @"h")];
    [app_menu addItem:item(@"Hide Others", @selector(hideOtherApplications:), @"h",
                           NSEventModifierFlagCommand | NSEventModifierFlagOption)];
    [app_menu addItem:item(@"Show All", @selector(unhideAllApplications:), @"")];
    [app_menu addItem:NSMenuItem.separatorItem];
    [app_menu addItem:item([@"Quit " stringByAppendingString:name], @selector(terminate:), @"q")];
    app_item.submenu = app_menu;
    [g_main_menu addItem:app_item];

    // Edit: routed to the focused field.
    NSMenuItem* edit_item = [[NSMenuItem alloc] init];
    NSMenu* edit = [[NSMenu alloc] initWithTitle:@"Edit"];
    NSMenuItem* i;
    i = item(@"Undo", @selector(dilUndo:), @"z"); i.target = g_menu_target; [edit addItem:i];
    i = item(@"Redo", @selector(dilRedo:), @"z", NSEventModifierFlagCommand | NSEventModifierFlagShift);
    i.target = g_menu_target; [edit addItem:i];
    [edit addItem:NSMenuItem.separatorItem];
    i = item(@"Cut", @selector(dilCut:), @"x"); i.target = g_menu_target; [edit addItem:i];
    i = item(@"Copy", @selector(dilCopy:), @"c"); i.target = g_menu_target; [edit addItem:i];
    i = item(@"Paste", @selector(dilPaste:), @"v"); i.target = g_menu_target; [edit addItem:i];
    i = item(@"Select All", @selector(dilSelectAll:), @"a"); i.target = g_menu_target; [edit addItem:i];
    [edit addItem:NSMenuItem.separatorItem];
    // The system's own: dictation, the emoji & symbols picker (⌃⌘Space).
    [edit addItem:item(@"Start Dictation…", NSSelectorFromString(@"startDictation:"), @"")];
    [edit addItem:item(@"Emoji & Symbols", @selector(orderFrontCharacterPalette:), @" ",
                       NSEventModifierFlagCommand | NSEventModifierFlagControl)];
    edit_item.submenu = edit;
    [g_main_menu addItem:edit_item];

    // Window.
    NSMenuItem* win_item = [[NSMenuItem alloc] init];
    NSMenu* wm = [[NSMenu alloc] initWithTitle:@"Window"];
    [wm addItem:item(@"Minimize", @selector(performMiniaturize:), @"m")];
    [wm addItem:item(@"Zoom", @selector(performZoom:), @"")];
    i = item(@"Enter Full Screen", @selector(toggleFullScreenItem:), @"f",
             NSEventModifierFlagCommand | NSEventModifierFlagControl);
    i.target = g_menu_target;
    [wm addItem:i];
    i = item(@"Close", @selector(closeKeyWindow:), @"w");
    i.target = g_menu_target;
    [wm addItem:i];
    [wm addItem:NSMenuItem.separatorItem];
    [wm addItem:item(@"Bring All to Front", @selector(arrangeInFront:), @"")];
    win_item.submenu = wm;
    [g_main_menu addItem:win_item];
    NSApp.windowsMenu = wm;

    NSApp.mainMenu = g_main_menu;
    [NSApp finishLaunching];
}

void set_app_menus(const std::vector<MenuItem>& menus)
{
    if (!g_main_menu)
        return;
    for (NSInteger k = 0; k < g_app_menus_n; ++k)
        [g_main_menu removeItemAtIndex:g_app_menus_at];
    g_app_menus_n = 0;
    if (getenv("DIL_LOG_WINDOWS"))
    {
        std::string line;
        for (const MenuItem& m : menus)
        {
            line += m.title + " [";
            for (const MenuItem& c : m.children)
                line += (c.separator ? std::string("---") : c.title + (c.enabled ? "" : " (disabled)") +
                                                             (c.checkable ? (c.checked ? " (x)" : " ( )") : "")) + "; ";
            line += "] ";
        }
        LOGI("native menus: %s", line.c_str());
    }
    for (const MenuItem& m : menus)
    {
        NSMenuItem* top = [[NSMenuItem alloc] initWithTitle:ns(m.title) action:nil keyEquivalent:@""];
        top.submenu = build_menu(m.children, ns(m.title));
        [g_main_menu insertItem:top atIndex:g_app_menus_at + g_app_menus_n];
        ++g_app_menus_n;
    }
}

void activate_app() { [NSApp activateIgnoringOtherApps:YES]; }

void quit_answer(bool go)
{
    if (!g_quit_waits)
        return;
    g_quit_waits = false;
    if (go && g_cb.should_quit && !g_cb.should_quit())
        go = false;
    if (go)
        g_quitting = true;
    [NSApp replyToApplicationShouldTerminate:go ? YES : NO];
}

bool perform_menu(const std::string& path)
{
    NSMenu* menu = NSApp.mainMenu;
    NSArray<NSString*>* parts = [ns(path) componentsSeparatedByString:@"/"];
    for (NSUInteger k = 0; k < parts.count && menu; ++k)
    {
        const NSInteger i = [menu indexOfItemWithTitle:parts[k]];
        if (i < 0)
            return false;
        NSMenuItem* it = [menu itemAtIndex:i];
        if (k + 1 == parts.count)
        {
            [menu update];
            if (!it.enabled)
                return false;
            [menu performActionForItemAtIndex:i];
            return true;
        }
        menu = it.submenu;
    }
    return false;
}

} // namespace mac
} // namespace desktop
} // namespace dil
