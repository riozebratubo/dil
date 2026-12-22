// DIL platform support: the iPhone and iPad. See dil_view_uikit.h.
//
// The scene and its window, the view controller, DIL's view (touches, hover, the iPad pointer's scroll and pinch,
// the Apple Pencil, hardware keys, the edge swipe, UITextInput), the surfaces (CAMetalLayer, CAEAGLLayer), the run
// loop and its display link, and what the system tells the app about its look.

#include "dil/support/ios/dil_view_uikit.h"

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/support/dil_desktop.h"
#include "dil/support/dil_desktop_host.h"
#include "dil/support/ios/dil_a11y_uikit.h"

#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#import <Metal/Metal.h>
#import <OpenGLES/EAGL.h>
#import <OpenGLES/EAGLDrawable.h>
#import <OpenGLES/ES3/gl.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <dlfcn.h>
#include <math.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace dhost = dil::desktop::host;

@class DilView;
@class DilViewController;

namespace dil {
namespace desktop {
namespace ios {

namespace {

ViewState g_state;
Callbacks g_cb;
Surface   g_preferred = Surface::Metal;
Surface   g_surface   = Surface::GL;

UIWindow*          g_window = nil;
DilViewController* g_vc     = nil;
DilView*           g_view   = nil;

dil::TextInput* g_ime_target = nullptr;

bool g_status_dark_content = false;   // the status bar's light-content request
int  g_status_manifest     = 0;       // 0 follows the app, 1 light, 2 dark, 3 hidden
bool g_full_screen         = false;
bool g_keep_awake          = false;

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

std::u32string u32_of(NSString* s)
{
    std::u32string out;
    const NSUInteger n = s.length;
    out.reserve(n);
    for (NSUInteger i = 0; i < n; ++i)
    {
        unichar c = [s characterAtIndex:i];
        if (CFStringIsSurrogateHighCharacter(c) && i + 1 < n)
        {
            unichar d = [s characterAtIndex:i + 1];
            if (CFStringIsSurrogateLowCharacter(d))
            {
                out.push_back((char32_t)CFStringGetLongCharacterForSurrogatePair(c, d));
                ++i;
                continue;
            }
        }
        out.push_back((char32_t)c);
    }
    return out;
}

NSString* ns_of(const std::u32string& s)
{
    NSMutableString* m = [NSMutableString stringWithCapacity:s.size()];
    for (char32_t c : s)
    {
        if (c < 0x10000)
        {
            unichar u = (unichar)c;
            [m appendString:[NSString stringWithCharacters:&u length:1]];
        }
        else
        {
            UTF32Char x = (UTF32Char)c;
            [m appendString:[[NSString alloc] initWithBytes:&x length:4 encoding:NSUTF32LittleEndianStringEncoding]];
        }
    }
    return m;
}

// Code point index <-> UTF-16 offset in `s` (the editor counts code points, UIKit counts UTF-16 units).
NSUInteger u16_of_cp(NSString* s, int cp)
{
    NSUInteger i = 0;
    const NSUInteger n = s.length;
    for (int k = 0; k < cp && i < n; ++k)
    {
        unichar c = [s characterAtIndex:i];
        i += (CFStringIsSurrogateHighCharacter(c) && i + 1 < n && CFStringIsSurrogateLowCharacter([s characterAtIndex:i + 1])) ? 2 : 1;
    }
    return i;
}

int cp_of_u16(NSString* s, NSUInteger at)
{
    int cp = 0;
    NSUInteger i = 0;
    const NSUInteger n = std::min(at, s.length);
    while (i < n)
    {
        unichar c = [s characterAtIndex:i];
        i += (CFStringIsSurrogateHighCharacter(c) && i + 1 < s.length && CFStringIsSurrogateLowCharacter([s characterAtIndex:i + 1])) ? 2 : 1;
        ++cp;
    }
    return cp;
}

} // namespace

ViewState& state() { return g_state; }

double now_seconds() { return dhost::now_seconds(); }

Surface surface() { return g_surface; }

void* root_view_controller() { return (__bridge void*)g_vc; }
void* root_view() { return (__bridge void*)g_view; }

dil::TextInput* ime_target() { return g_ime_target; }

} // namespace ios
} // namespace desktop
} // namespace dil

namespace ios = dil::desktop::ios;

//=============================================================================
// The loop
//=============================================================================

@interface DilLinkTarget : NSObject
- (void)tick:(CADisplayLink*)l;
@end

namespace dil {
namespace desktop {
namespace ios {
namespace loop {

namespace {

void (*g_frame)() = nullptr;
CFRunLoopSourceRef   g_wake  = nullptr;
CFRunLoopObserverRef g_obs   = nullptr;
CFRunLoopTimerRef    g_timer = nullptr;
double               g_timer_at = dil::kNever;
CADisplayLink*       g_link  = nil;
DilLinkTarget*       g_target = nil;
std::atomic<uint64_t> g_ticks{ 0 };
std::atomic<bool>     g_link_on{ false };
int                   g_idle_ticks = 0;
bool                  g_link_high = true;

void wake_perform(void*) {}

void observer_cb(CFRunLoopObserverRef, CFRunLoopActivity, void*)
{
    if (g_frame)
        g_frame();
}

void timer_cb(CFRunLoopTimerRef, void*)
{
    // Waking is all it has to do: the observer runs the frame as the loop goes back to sleep.
}

} // namespace

void init(void (*frame)())
{
    g_frame = frame;
    CFRunLoopRef rl = CFRunLoopGetMain();
    if (g_wake)
        return;
    CFRunLoopSourceContext ctx{};
    ctx.perform = &wake_perform;
    g_wake = CFRunLoopSourceCreate(nullptr, 0, &ctx);
    CFRunLoopAddSource(rl, g_wake, kCFRunLoopCommonModes);
    g_obs = CFRunLoopObserverCreate(nullptr, kCFRunLoopBeforeWaiting, true, 0, &observer_cb, nullptr);
    CFRunLoopAddObserver(rl, g_obs, kCFRunLoopCommonModes);
    request();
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

void animate(bool on, bool high)
{
    if (on)
    {
        g_idle_ticks = 0;
        if (!g_link)
        {
            g_target = [[DilLinkTarget alloc] init];
            g_link   = [CADisplayLink displayLinkWithTarget:g_target selector:@selector(tick:)];
            [g_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
            g_link.paused = YES;
        }
        // ProMotion: up to 120 Hz while something animates, 60 otherwise (Q12; CADisableMinimumFrameDurationOnPhone
        // in the Info.plist lets a phone go over 60).
        if (@available(iOS 15.0, *))
        {
            if (high != g_link_high || !g_link_on.load())
            {
                g_link_high = high;
                g_link.preferredFrameRateRange = high ? CAFrameRateRangeMake(60, 120, 120) : CAFrameRateRangeMake(30, 60, 60);
            }
        }
        if (!g_link_on.load())
        {
            g_link.paused = NO;
            g_link_on     = true;
        }
        return;
    }
    // Off once a few ticks went by with nothing to animate: starting and stopping every frame costs more.
    static uint64_t seen = 0;
    const uint64_t  now  = g_ticks.load(std::memory_order_relaxed);
    if (now == seen)
        return;
    seen = now;
    if (g_link_on.load() && ++g_idle_ticks > 30)
    {
        g_link.paused = YES;
        g_link_on     = false;
    }
}

uint64_t ticks() { return g_ticks.load(std::memory_order_relaxed); }

} // namespace loop
} // namespace ios
} // namespace desktop
} // namespace dil

@implementation DilLinkTarget
- (void)tick:(CADisplayLink*)l
{
    (void)l;
    ios::loop::g_ticks.fetch_add(1, std::memory_order_relaxed);
    ios::loop::request();
}
@end

//=============================================================================
// Text input: positions and ranges
//=============================================================================

@interface DilTextPosition : UITextPosition
@property(nonatomic) NSInteger offset;
+ (instancetype)at:(NSInteger)o;
@end

@implementation DilTextPosition
+ (instancetype)at:(NSInteger)o
{
    DilTextPosition* p = [[DilTextPosition alloc] init];
    p.offset = o;
    return p;
}
@end

@interface DilTextRange : UITextRange
@property(nonatomic) NSRange range;
+ (instancetype)of:(NSRange)r;
@end

@implementation DilTextRange
+ (instancetype)of:(NSRange)r
{
    DilTextRange* x = [[DilTextRange alloc] init];
    x.range = r;
    return x;
}
- (UITextPosition*)start { return [DilTextPosition at:(NSInteger)_range.location]; }
- (UITextPosition*)end { return [DilTextPosition at:(NSInteger)(_range.location + _range.length)]; }
- (BOOL)isEmpty { return _range.length == 0; }
@end

//=============================================================================
// The view
//=============================================================================

@interface DilView : UIView <UITextInput, UIGestureRecognizerDelegate>
{
@public
    NSMutableString* mText;       // the mirror of the focused editor's text, composition included
    NSRange          mSel;
    NSRange          mMark;       // location NSNotFound when nothing is composing
    UITextInputStringTokenizer* mTokenizer;
    // Pointers: the touches down, and the id each has.
    std::vector<std::pair<void*, int>> touches;
    // A trackpad pinch, as two touch points round where it started.
    BOOL  pinching;
    float p_cx, p_cy, p_span;
    BOOL  hoverActive;
    BOOL  wantKeyboard;     // a touch came while an editor has focus and the keyboard is down: bring it back
    UIEditMenuInteraction* menu;
}
@property(nonatomic, weak) id<UITextInputDelegate> inputDelegate;
@property(nonatomic, copy) NSDictionary<NSAttributedStringKey, id>* markedTextStyle;
@property(nonatomic) UIKeyboardType keyboardType;
@property(nonatomic) UIReturnKeyType returnKeyType;
@property(nonatomic) UITextAutocorrectionType autocorrectionType;
@property(nonatomic) UITextAutocapitalizationType autocapitalizationType;
@property(nonatomic) UITextSpellCheckingType spellCheckingType;
@property(nonatomic, getter=isSecureTextEntry) BOOL secureTextEntry;
@property(nonatomic) BOOL enablesReturnKeyAutomatically;
@property(nonatomic) UIKeyboardAppearance keyboardAppearance;
@property(nonatomic, copy) UITextContentType textContentType;
@property(nonatomic) UITextSmartQuotesType smartQuotesType;
@property(nonatomic) UITextSmartDashesType smartDashesType;
@property(nonatomic) UITextSmartInsertDeleteType smartInsertDeleteType;
- (void)syncMirrorFromEditor;
- (void)applyMirror;
- (BOOL)deliverPress:(UIPress*)p down:(BOOL)down;
- (void)applyTraits;
- (void)updateMetrics;
- (CGFloat)pixelScale;
- (void)keyboardFrameChanged:(NSNotification*)n;
@end

namespace dil {
namespace desktop {
namespace ios {
namespace {

void notify_dirty()
{
    g_state.wants_frame = true;
    loop::request();
}

CGFloat screen_scale(UIView* v)
{
    UIScreen* s = v.window.screen ?: UIScreen.mainScreen;
    return s.nativeScale > 0 ? s.nativeScale : s.scale;
}

float to_px(UIView* v, CGFloat pt) { return (float)(pt * screen_scale(v)); }

dil::PointerDevice device_of(UITouch* t)
{
    switch (t.type)
    {
    case UITouchTypePencil: return dil::PointerDevice::Stylus;
    case UITouchTypeIndirectPointer: return dil::PointerDevice::Mouse;
    default: return dil::PointerDevice::Touch;
    }
}

float pressure_of(UITouch* t)
{
    if (t.maximumPossibleForce > 0 && (t.type == UITouchTypePencil || t.force > 0))
        return (float)std::max(0.01, std::min(1.0, t.force / t.maximumPossibleForce));
    return 1.0f;
}

uint8_t button_of(UIEvent* e)
{
    if (@available(iOS 13.4, *))
    {
        if (e.buttonMask & UIEventButtonMaskSecondary)
            return dil::kRightButton;
    }
    return dil::kLeftButton;
}

} // namespace
} // namespace ios
} // namespace desktop
} // namespace dil

//-----------------------------------------------------------------------------
// The key for a hardware key (a UIKeyboardHIDUsage), and what it types
//-----------------------------------------------------------------------------

namespace {

// DIL's number for a key by its HID usage, 0 for one that is only a character (those type, and reach DIL through
// the input method or as text with the key).
int dil_key_of(UIKeyboardHIDUsage u, BOOL& keypad)
{
    using namespace dil::keys;
    keypad = NO;
    if (u >= UIKeyboardHIDUsageKeyboardA && u <= UIKeyboardHIDUsageKeyboardZ)
        return Key_A + (int)(u - UIKeyboardHIDUsageKeyboardA);
    if (u >= UIKeyboardHIDUsageKeyboard1 && u <= UIKeyboardHIDUsageKeyboard9)
        return '1' + (int)(u - UIKeyboardHIDUsageKeyboard1);
    if (u == UIKeyboardHIDUsageKeyboard0)
        return '0';
    if (u >= UIKeyboardHIDUsageKeyboardF1 && u <= UIKeyboardHIDUsageKeyboardF12)
        return Key_F1 + (int)(u - UIKeyboardHIDUsageKeyboardF1);
    if (u >= UIKeyboardHIDUsageKeyboardF13 && u <= UIKeyboardHIDUsageKeyboardF24)
        return Key_F1 + 12 + (int)(u - UIKeyboardHIDUsageKeyboardF13);
    switch (u)
    {
    case UIKeyboardHIDUsageKeyboardReturnOrEnter: return Key_Return;
    case UIKeyboardHIDUsageKeyboardEscape: return Key_Escape;
    case UIKeyboardHIDUsageKeyboardDeleteOrBackspace: return Key_Backspace;
    case UIKeyboardHIDUsageKeyboardTab: return Key_Tab;
    case UIKeyboardHIDUsageKeyboardSpacebar: return Key_Space;
    case UIKeyboardHIDUsageKeyboardHyphen: return '-';
    case UIKeyboardHIDUsageKeyboardEqualSign: return '=';
    case UIKeyboardHIDUsageKeyboardOpenBracket: return '[';
    case UIKeyboardHIDUsageKeyboardCloseBracket: return ']';
    case UIKeyboardHIDUsageKeyboardBackslash: return '\\';
    case UIKeyboardHIDUsageKeyboardSemicolon: return ';';
    case UIKeyboardHIDUsageKeyboardQuote: return '\'';
    case UIKeyboardHIDUsageKeyboardGraveAccentAndTilde: return '`';
    case UIKeyboardHIDUsageKeyboardComma: return ',';
    case UIKeyboardHIDUsageKeyboardPeriod: return '.';
    case UIKeyboardHIDUsageKeyboardSlash: return '/';
    case UIKeyboardHIDUsageKeyboardCapsLock: return Key_CapsLock;
    case UIKeyboardHIDUsageKeyboardPrintScreen: return Key_Print;
    case UIKeyboardHIDUsageKeyboardPause: return Key_Pause;
    case UIKeyboardHIDUsageKeyboardInsert: return Key_Insert;
    case UIKeyboardHIDUsageKeyboardHome: return Key_Home;
    case UIKeyboardHIDUsageKeyboardPageUp: return Key_PageUp;
    case UIKeyboardHIDUsageKeyboardDeleteForward: return Key_Delete;
    case UIKeyboardHIDUsageKeyboardEnd: return Key_End;
    case UIKeyboardHIDUsageKeyboardPageDown: return Key_PageDown;
    case UIKeyboardHIDUsageKeyboardRightArrow: return Key_Right;
    case UIKeyboardHIDUsageKeyboardLeftArrow: return Key_Left;
    case UIKeyboardHIDUsageKeyboardDownArrow: return Key_Down;
    case UIKeyboardHIDUsageKeyboardUpArrow: return Key_Up;
    case UIKeyboardHIDUsageKeypadNumLock: keypad = YES; return Key_NumLock;
    case UIKeyboardHIDUsageKeypadSlash: keypad = YES; return '/';
    case UIKeyboardHIDUsageKeypadAsterisk: keypad = YES; return '*';
    case UIKeyboardHIDUsageKeypadHyphen: keypad = YES; return '-';
    case UIKeyboardHIDUsageKeypadPlus: keypad = YES; return '+';
    case UIKeyboardHIDUsageKeypadEnter: keypad = YES; return Key_Enter;
    case UIKeyboardHIDUsageKeypadPeriod: keypad = YES; return '.';
    case UIKeyboardHIDUsageKeypadEqualSign: keypad = YES; return '=';
    case UIKeyboardHIDUsageKeyboardLeftShift:
    case UIKeyboardHIDUsageKeyboardRightShift: return Key_Shift;
    case UIKeyboardHIDUsageKeyboardLeftControl:
    case UIKeyboardHIDUsageKeyboardRightControl: return Key_Control;
    case UIKeyboardHIDUsageKeyboardLeftAlt:
    case UIKeyboardHIDUsageKeyboardRightAlt: return Key_Alt;
    case UIKeyboardHIDUsageKeyboardLeftGUI:
    case UIKeyboardHIDUsageKeyboardRightGUI: return Key_Meta;
    default: break;
    }
    if (u >= UIKeyboardHIDUsageKeypad1 && u <= UIKeyboardHIDUsageKeypad9)
    {
        keypad = YES;
        return '1' + (int)(u - UIKeyboardHIDUsageKeypad1);
    }
    if (u == UIKeyboardHIDUsageKeypad0)
    {
        keypad = YES;
        return '0';
    }
    return 0;
}

int dil_mods_of(UIKeyModifierFlags f)
{
    using namespace dil::keys;
    int m = 0;
    if (f & UIKeyModifierShift) m |= ShiftModifier;
    if (f & UIKeyModifierControl) m |= MetaModifier;      // physical: from_host() makes them logical
    if (f & UIKeyModifierAlternate) m |= AltModifier;
    if (f & UIKeyModifierCommand) m |= ControlModifier;   // (⌘ is ControlModifier on the Mac)
    return m;
}

// Whether a key is text (it types a character) rather than an action.
bool types_text(int key, int logical_mods)
{
    using namespace dil::keys;
    if (logical_mods & (ControlModifier | MetaModifier))
        return false;
    if (key == Key_Space)
        return true;
    return (key >= '0' && key <= '9') || (key >= Key_A && key <= Key_Z) || key == '-' || key == '=' || key == '[' ||
           key == ']' || key == '\\' || key == ';' || key == '\'' || key == '`' || key == ',' || key == '.' ||
           key == '/' || key == '*' || key == '+';
}

} // namespace

//-----------------------------------------------------------------------------
// The two kinds of view: what their layer is
//-----------------------------------------------------------------------------

@interface DilMetalView : DilView
@end
@implementation DilMetalView
+ (Class)layerClass { return [CAMetalLayer class]; }
@end

@interface DilGLView : DilView
@end
@implementation DilGLView
+ (Class)layerClass { return [CAEAGLLayer class]; }
@end

//-----------------------------------------------------------------------------
// The GL surface (EAGL)
//-----------------------------------------------------------------------------

namespace dil {
namespace desktop {
namespace ios {
namespace {

EAGLContext* g_ctx = nil;
GLuint       g_fbo = 0, g_rb = 0;
int          g_rb_w = 0, g_rb_h = 0;

void gl_forget()
{
    if (g_ctx && [EAGLContext currentContext] == g_ctx)
    {
        if (g_fbo) glDeleteFramebuffers(1, &g_fbo);
        if (g_rb) glDeleteRenderbuffers(1, &g_rb);
    }
    g_fbo = g_rb = 0;
    g_rb_w = g_rb_h = 0;
}

} // namespace

bool gl_make_current()
{
    if (!g_ctx)
    {
        g_ctx = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES3];
        if (!g_ctx)
        {
            dil::log_error("dilapp", "no OpenGL ES 3 context could be made");
            return false;
        }
    }
    return [EAGLContext setCurrentContext:g_ctx];
}

bool gl_bind_frame()
{
    if (g_surface != Surface::GL || !g_view || !g_ctx)
        return false;
    if (!g_fbo)
    {
        glGenFramebuffers(1, &g_fbo);
        glGenRenderbuffers(1, &g_rb);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    if (g_rb_w != g_state.fb_w || g_rb_h != g_state.fb_h || g_state.gl_pending)
    {
        glBindRenderbuffer(GL_RENDERBUFFER, g_rb);
        CAEAGLLayer* l = (CAEAGLLayer*)g_view.layer;
        if (![g_ctx renderbufferStorage:GL_RENDERBUFFER fromDrawable:l])
        {
            dil::log_error("dilapp", "the renderbuffer could not be attached to the layer");
            return false;
        }
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_rb);
        GLint w = 0, h = 0;
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &w);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &h);
        g_rb_w = w;
        g_rb_h = h;
        g_state.gl_pending = false;
    }
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

bool gl_present()
{
    if (!g_ctx)
        return false;
    glBindRenderbuffer(GL_RENDERBUFFER, g_rb);
    return [g_ctx presentRenderbuffer:GL_RENDERBUFFER];
}

void* gl_proc(const char* name)
{
    return dlsym(RTLD_DEFAULT, name);
}

void* metal_layer()
{
    return g_surface == Surface::Metal && g_view ? (__bridge void*)g_view.layer : nullptr;
}

void* metal_device()
{
    if (g_surface != Surface::Metal || !g_view)
        return nullptr;
    return (__bridge void*)((CAMetalLayer*)g_view.layer).device;
}

} // namespace ios
} // namespace desktop
} // namespace dil

//=============================================================================
// DilView
//=============================================================================

@implementation DilView

- (instancetype)initWithFrame:(CGRect)f
{
    if (!(self = [super initWithFrame:f]))
        return nil;
    mText = [NSMutableString string];
    mSel  = NSMakeRange(0, 0);
    mMark = NSMakeRange(NSNotFound, 0);
    self.multipleTouchEnabled = YES;
    self.opaque = YES;
    self.backgroundColor = UIColor.blackColor;
    self.clearsContextBeforeDrawing = NO;
    self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.contentMode = UIViewContentModeRedraw;
    mTokenizer = [[UITextInputStringTokenizer alloc] initWithTextInput:self];
    self.autocorrectionType = UITextAutocorrectionTypeDefault;
    self.keyboardType = UIKeyboardTypeDefault;
    self.returnKeyType = UIReturnKeyDefault;
    self.autocapitalizationType = UITextAutocapitalizationTypeNone;
    self.spellCheckingType = UITextSpellCheckingTypeDefault;
    self.smartQuotesType = UITextSmartQuotesTypeNo;
    self.smartDashesType = UITextSmartDashesTypeNo;
    self.smartInsertDeleteType = UITextSmartInsertDeleteTypeNo;

    NSNotificationCenter* nc = NSNotificationCenter.defaultCenter;
    [nc addObserver:self selector:@selector(keyboardFrameChanged:) name:UIKeyboardWillChangeFrameNotification object:nil];
    [nc addObserver:self selector:@selector(keyboardFrameChanged:) name:UIKeyboardWillHideNotification object:nil];

    // The edge swipe is Back (decision 10).
    UIScreenEdgePanGestureRecognizer* edge = [[UIScreenEdgePanGestureRecognizer alloc] initWithTarget:self action:@selector(edgeSwiped:)];
    edge.edges = UIRectEdgeLeft;
    edge.delegate = self;
    [self addGestureRecognizer:edge];

    // An iPad's pointer: hover, the trackpad's two-finger scroll and its pinch.
    UIHoverGestureRecognizer* hover = [[UIHoverGestureRecognizer alloc] initWithTarget:self action:@selector(hovered:)];
    [self addGestureRecognizer:hover];
    UIPanGestureRecognizer* scroll = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(scrolled:)];
    scroll.allowedScrollTypesMask = UIScrollTypeMaskAll;
    scroll.allowedTouchTypes = @[];
    scroll.cancelsTouchesInView = NO;
    [self addGestureRecognizer:scroll];
    UIPinchGestureRecognizer* pinch = [[UIPinchGestureRecognizer alloc] initWithTarget:self action:@selector(pinched:)];
    pinch.allowedTouchTypes = @[ @(UITouchTypeIndirectPointer) ];
    pinch.cancelsTouchesInView = NO;
    [self addGestureRecognizer:pinch];
    return self;
}

- (void)dealloc { [NSNotificationCenter.defaultCenter removeObserver:self]; }

- (BOOL)canBecomeFirstResponder { return YES; }

// ---- accessibility: the view is a container of the elements dil::a11y describes (dil_a11y_uikit.mm) ---------------

- (BOOL)isAccessibilityElement { return NO; }

- (NSArray*)accessibilityElements
{
    return (__bridge_transfer NSArray*)ios::a11y::elements();
}

- (BOOL)accessibilityPerformEscape { return ios::a11y::escape(); }

- (BOOL)accessibilityScroll:(UIAccessibilityScrollDirection)d { return ios::a11y::scroll((int)d); }

// ---- size, scale, insets ---------------------------------------------------------

- (CGFloat)pixelScale { return ios::screen_scale(self); }

- (void)updateMetrics
{
    ios::ViewState& s = ios::g_state;
    const CGFloat scale = [self pixelScale];
    const CGRect  b     = self.bounds;
    const UIEdgeInsets in = self.safeAreaInsets;
    const int fw = (int)lround(b.size.width * scale), fh = (int)lround(b.size.height * scale);
    const bool changed = fw != s.fb_w || fh != s.fb_h || (float)scale != s.scale || in.left != s.safe_l ||
                         in.top != s.safe_t || in.right != s.safe_r || in.bottom != s.safe_b;
    if (self.contentScaleFactor != scale)
        self.contentScaleFactor = scale;
    if (fw != s.fb_w || fh != s.fb_h || (float)scale != s.scale)
    {
        if (ios::g_surface == ios::Surface::Metal)
        {
            CAMetalLayer* l = (CAMetalLayer*)self.layer;
            l.contentsScale = scale;
            l.drawableSize  = CGSizeMake(fw, fh);
        }
        else
            s.gl_pending = true;
    }
    s.fb_w = fw;
    s.fb_h = fh;
    s.scale = (float)scale;
    s.pt_w = (float)b.size.width;
    s.pt_h = (float)b.size.height;
    s.safe_l = (float)in.left;
    s.safe_t = (float)in.top;
    s.safe_r = (float)in.right;
    s.safe_b = (float)in.bottom;
    s.configured = fw > 0 && fh > 0;
    if (changed)
        s.resized = true;
    ios::notify_dirty();
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    [self updateMetrics];
}

- (void)safeAreaInsetsDidChange
{
    [super safeAreaInsetsDidChange];
    [self updateMetrics];
}

- (void)didMoveToWindow
{
    [super didMoveToWindow];
    if (self.window)
        [self updateMetrics];
}

- (void)keyboardFrameChanged:(NSNotification*)n
{
    if (!self.window)
        return;
    CGFloat h = 0;
    if (![n.name isEqualToString:UIKeyboardWillHideNotification])
    {
        const CGRect end = [n.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];
        const CGRect in  = [self convertRect:[self.window convertRect:end fromWindow:nil] fromView:self.window];
        h = std::max<CGFloat>(0, CGRectGetMaxY(self.bounds) - CGRectGetMinY(in));
        // An undocked, floating or hardware keyboard's shortcut bar covers little of the screen: take what it covers.
        if (CGRectGetMinY(in) >= CGRectGetMaxY(self.bounds))
            h = 0;
    }
    if ((float)h != ios::g_state.keyboard)
    {
        ios::g_state.keyboard = (float)h;
        ios::notify_dirty();
    }
}

// ---- touches -----------------------------------------------------------------------

- (int)idOf:(UITouch*)t create:(BOOL)create
{
    void* key = (__bridge void*)t;
    for (auto& p : touches)
        if (p.first == key)
            return p.second;
    if (!create)
        return -1;
    int id = 0;
    for (;; ++id)
    {
        bool used = false;
        for (auto& p : touches)
            used = used || p.second == id;
        if (!used)
            break;
    }
    touches.push_back({ key, id });
    return id;
}

- (void)forget:(UITouch*)t
{
    void* key = (__bridge void*)t;
    for (size_t i = 0; i < touches.size(); ++i)
        if (touches[i].first == key)
        {
            touches.erase(touches.begin() + (long)i);
            return;
        }
}

- (void)touchesBegan:(NSSet<UITouch*>*)ts withEvent:(UIEvent*)e
{
    // The keyboard was put away (Done, a swipe down, the system's dismiss key) while the editor kept its focus: a touch is
    // the person asking for it again. The editor's poll brings it back, unless the touch takes the focus away.
    if (ios::g_ime_target && !self.isFirstResponder)
        wantKeyboard = YES;
    const double now = ios::now_seconds();
    for (UITouch* t in ts)
    {
        const CGPoint p = [t locationInView:self];
        const int id = [self idOf:t create:YES];
        dil::input::press(id, ios::to_px(self, p.x), ios::to_px(self, p.y), now, ios::device_of(t), ios::button_of(e),
                          ios::pressure_of(t), ios::g_state.session);
    }
    ios::notify_dirty();
}

- (void)touchesMoved:(NSSet<UITouch*>*)ts withEvent:(UIEvent*)e
{
    (void)e;
    const double now = ios::now_seconds();
    for (UITouch* t in ts)
    {
        const int id = [self idOf:t create:NO];
        if (id < 0)
            continue;
        const CGPoint p = [t locationInView:self];
        dil::input::move(id, ios::to_px(self, p.x), ios::to_px(self, p.y), now, ios::device_of(t), ios::pressure_of(t),
                         ios::g_state.session);
    }
    ios::notify_dirty();
}

- (void)touchesEnded:(NSSet<UITouch*>*)ts withEvent:(UIEvent*)e
{
    const double now = ios::now_seconds();
    for (UITouch* t in ts)
    {
        const int id = [self idOf:t create:NO];
        if (id < 0)
            continue;
        const CGPoint p = [t locationInView:self];
        dil::input::release(id, ios::to_px(self, p.x), ios::to_px(self, p.y), now, ios::device_of(t), ios::button_of(e),
                            ios::g_state.session);
        [self forget:t];
    }
    ios::notify_dirty();
}

- (void)touchesCancelled:(NSSet<UITouch*>*)ts withEvent:(UIEvent*)e
{
    (void)e;
    (void)ts;
    // The system took the gesture away (a call, the edge swipe, a system
    // gesture, a recognizer claiming some of the fingers): the whole sequence
    // is cancelled. Cancelling only once the last
    // finger was cancelled left a cancelled one pressed in DIL, never
    // released, while another stayed down (review 2026-11-08); a finger still
    // down is no longer followed, and its next touchesBegan starts afresh.
    touches.clear();
    dil::input::cancel(ios::now_seconds(), ios::g_state.session);
    ios::notify_dirty();
}

// An Apple Pencil's or a mouse's hover, with nothing pressed.
- (void)hovered:(UIHoverGestureRecognizer*)g
{
    const double now = ios::now_seconds();
    const CGPoint p  = [g locationInView:self];
    switch (g.state)
    {
    case UIGestureRecognizerStateBegan:
    case UIGestureRecognizerStateChanged:
        if (touches.empty())
            dil::input::hover(ios::to_px(self, p.x), ios::to_px(self, p.y), now, dil::PointerDevice::Mouse, ios::g_state.session);
        hoverActive = YES;
        break;
    default:
        if (hoverActive)
            dil::input::leave(now, ios::g_state.session);
        hoverActive = NO;
        break;
    }
    ios::notify_dirty();
}

// The trackpad's or a mouse wheel's scroll: precise scrolling, as the Mac's (40 points a notch).
- (void)scrolled:(UIPanGestureRecognizer*)g
{
    static CGPoint last;
    if (g.state == UIGestureRecognizerStateBegan)
        last = CGPointZero;
    const CGPoint t = [g translationInView:self];
    const CGPoint d = CGPointMake(t.x - last.x, t.y - last.y);
    last = t;
    if (g.state == UIGestureRecognizerStateChanged || g.state == UIGestureRecognizerStateBegan)
    {
        const CGPoint at = [g locationInView:self];
        dil::input::wheel(ios::to_px(self, at.x), ios::to_px(self, at.y), -(float)d.x / 40.0f, (float)d.y / 40.0f,
                          ios::now_seconds(), ios::g_state.session);
        ios::notify_dirty();
    }
}

// The trackpad's pinch: two touch points a PinchHandler can hear, round where it started.
- (void)pinched:(UIPinchGestureRecognizer*)g
{
    const double now = ios::now_seconds();
    const CGPoint at = [g locationInView:self];
    const float sc = (float)[self pixelScale];
    ios::ViewState& s = ios::g_state;
    auto points = [&](float span, float& ax, float& ay, float& bx, float& by) {
        ax = p_cx - span / 2; ay = p_cy; bx = p_cx + span / 2; by = p_cy;
    };
    float ax, ay, bx, by;
    switch (g.state)
    {
    case UIGestureRecognizerStateBegan:
        p_cx = (float)at.x * sc;
        p_cy = (float)at.y * sc;
        p_span = 100.0f * sc;
        pinching = YES;
        points(p_span, ax, ay, bx, by);
        dil::input::press(100, ax, ay, now, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f, s.session);
        dil::input::press(101, bx, by, now, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f, s.session);
        break;
    case UIGestureRecognizerStateChanged:
        if (!pinching)
            break;
        points(std::max(4.0f, 100.0f * sc * (float)g.scale), ax, ay, bx, by);
        dil::input::move(100, ax, ay, now, dil::PointerDevice::Touch, 1.0f, s.session);
        dil::input::move(101, bx, by, now, dil::PointerDevice::Touch, 1.0f, s.session);
        break;
    default:
        if (!pinching)
            break;
        pinching = NO;
        points(std::max(4.0f, 100.0f * sc * (float)g.scale), ax, ay, bx, by);
        dil::input::release(100, ax, ay, now, dil::PointerDevice::Touch, dil::kLeftButton, s.session);
        dil::input::release(101, bx, by, now, dil::PointerDevice::Touch, dil::kLeftButton, s.session);
        break;
    }
    ios::notify_dirty();
}

// Back: the swipe from the leading edge (decision 10).
- (void)edgeSwiped:(UIScreenEdgePanGestureRecognizer*)g
{
    if (g.state != UIGestureRecognizerStateEnded)
        return;
    const CGPoint v = [g velocityInView:self];
    const CGPoint t = [g translationInView:self];
    if (t.x < 50 && v.x < 400)
        return;
    const double now = ios::now_seconds();
    dhost::deliver_back_button(true, now, ios::g_state.session);
    dhost::deliver_back_button(false, now, ios::g_state.session);
    ios::notify_dirty();
}

- (BOOL)gestureRecognizer:(UIGestureRecognizer*)a shouldRecognizeSimultaneouslyWithGestureRecognizer:(UIGestureRecognizer*)b
{
    (void)a;
    (void)b;
    return YES;
}

// ---- hardware keys -------------------------------------------------------------------

- (BOOL)deliverPress:(UIPress*)p down:(BOOL)down
{
    UIKey* k = p.key;
    if (!k)
        return NO;
    BOOL keypad = NO;
    int key = dil_key_of(k.keyCode, keypad);
    if (!key)
        return NO;
    int mods = dil_mods_of(k.modifierFlags);
    if (keypad)
        mods |= dil::keys::KeypadModifier;
    if (key == dil::keys::Key_Tab && (mods & dil::keys::ShiftModifier))
        key = dil::keys::Key_Backtab;
    mods = dil::keys::from_host(mods);
    // ⌘[ is Back, as in Safari (decision 10); Esc is Back through DIL's own route already.
    if (key == '[' && (mods & ~dil::keys::ShiftModifier) == dil::keys::ControlModifier)
    {
        key  = dil::keys::Key_Back;
        mods = 0;
    }
    // A key that types goes to the input method while an editor has the keyboard: it arrives as text.
    if (ios::g_ime_target && types_text(key, mods))
        return NO;
    // Otherwise a key event, with what it types for a Keys handler.
    NSString* chars = k.characters;
    std::string text;
    if (down && types_text(key, mods) && chars.length)
        text = std::string(chars.UTF8String ?: "");
    dhost::deliver_key(key, mods, text.c_str(), down, NO, ios::now_seconds(), ios::g_state.session);
    ios::notify_dirty();
    return YES;
}

- (void)pressesBegan:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)e
{
    BOOL all = YES;
    for (UIPress* p in presses)
        all = [self deliverPress:p down:YES] && all;
    if (!all)
        [super pressesBegan:presses withEvent:e];
}

- (void)pressesEnded:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)e
{
    BOOL all = YES;
    for (UIPress* p in presses)
        all = [self deliverPress:p down:NO] && all;
    if (!all)
        [super pressesEnded:presses withEvent:e];
}

- (void)pressesCancelled:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)e
{
    [self pressesEnded:presses withEvent:e];
}

// The shortcuts the system's overlay lists (hold ⌘ on an iPad's keyboard).
- (NSArray<UIKeyCommand*>*)keyCommands
{
    NSMutableArray* a = [NSMutableArray array];
    struct { NSString* in; NSString* title; SEL sel; } items[] = {
        { @"c", @"Copy", @selector(dilCopy) }, { @"x", @"Cut", @selector(dilCut) },
        { @"v", @"Paste", @selector(dilPaste) }, { @"a", @"Select All", @selector(dilSelectAll) },
        { @"z", @"Undo", @selector(dilUndo) },
    };
    for (const auto& it : items)
    {
        UIKeyCommand* c = [UIKeyCommand commandWithTitle:it.title image:nil action:it.sel input:it.in
                                           modifierFlags:UIKeyModifierCommand propertyList:nil];
        c.wantsPriorityOverSystemBehavior = NO;
        [a addObject:c];
    }
    UIKeyCommand* redo = [UIKeyCommand commandWithTitle:@"Redo" image:nil action:@selector(dilRedo) input:@"z"
                                          modifierFlags:UIKeyModifierCommand | UIKeyModifierShift propertyList:nil];
    [a addObject:redo];
    return a;
}

- (BOOL)canPerformAction:(SEL)a withSender:(id)s
{
    (void)s;
    dil::TextInput* e = ios::g_ime_target;
    if (!e)
        return NO;
    if (a == @selector(copy:) || a == @selector(cut:) || a == @selector(dilCopy) || a == @selector(dilCut))
        return !e->selected_text().empty();
    if (a == @selector(paste:) || a == @selector(dilPaste))
        return e->can_paste();
    if (a == @selector(selectAll:) || a == @selector(dilSelectAll))
        return e->length() > 0;
    if (a == @selector(dilUndo)) return e->can_undo();
    if (a == @selector(dilRedo)) return e->can_redo();
    return [super canPerformAction:a withSender:s];
}

- (void)copy:(id)s { (void)s; if (ios::g_ime_target) ios::g_ime_target->copy(); }
- (void)cut:(id)s { (void)s; if (ios::g_ime_target) ios::g_ime_target->cut(); [self syncMirrorFromEditor]; }
- (void)paste:(id)s { (void)s; if (ios::g_ime_target) ios::g_ime_target->paste(); [self syncMirrorFromEditor]; }
- (void)selectAll:(id)s { (void)s; if (ios::g_ime_target) ios::g_ime_target->select_all(); [self syncMirrorFromEditor]; }
- (void)dilCopy { [self copy:nil]; }
- (void)dilCut { [self cut:nil]; }
- (void)dilPaste { [self paste:nil]; }
- (void)dilSelectAll { [self selectAll:nil]; }
- (void)dilUndo { if (ios::g_ime_target) ios::g_ime_target->undo(); [self syncMirrorFromEditor]; }
- (void)dilRedo { if (ios::g_ime_target) ios::g_ime_target->redo(); [self syncMirrorFromEditor]; }

// ---- the editor's mirror -----------------------------------------------------------------

// The mirror is the editor's text, with what is being composed inside it, as the input method sees it.
- (void)syncMirrorFromEditor
{
    dil::TextInput* e = ios::g_ime_target;
    if (!e)
        return;
    if (mMark.location != NSNotFound && !e->input_method_composing())
        mMark = NSMakeRange(NSNotFound, 0);
    if (mMark.location != NSNotFound)
        return;   // composing: the input method is the source
    NSString* t = ios::ns(e->text());
    const int a = std::min(e->selection_start(), e->selection_end());
    const int b = std::max(e->selection_start(), e->selection_end());
    NSUInteger from = ios::u16_of_cp(t, a), to = ios::u16_of_cp(t, b);
    if (a == b)
        from = to = ios::u16_of_cp(t, e->cursor_position());
    const NSRange sel = NSMakeRange(from, to - from);
    const BOOL text_changed = ![mText isEqualToString:t];
    const BOOL sel_changed  = !NSEqualRanges(sel, mSel);
    if (!text_changed && !sel_changed)
        return;
    id<UITextInputDelegate> d = self.inputDelegate;
    if (text_changed)
        [d textWillChange:self];
    else
        [d selectionWillChange:self];
    [mText setString:t];
    mSel = sel;
    if (text_changed)
        [d textDidChange:self];
    else
        [d selectionDidChange:self];
}

- (void)applyMirror
{
    dil::TextInput* e = ios::g_ime_target;
    if (!e)
        return;
    NSString* all = mText;
    const std::u32string full = ios::u32_of(all);
    const int ss = ios::cp_of_u16(all, mSel.location);
    const int se = ios::cp_of_u16(all, mSel.location + mSel.length);
    int cs = -1, ce = -1;
    if (mMark.location != NSNotFound)
    {
        cs = ios::cp_of_u16(all, mMark.location);
        ce = ios::cp_of_u16(all, mMark.location + mMark.length);
    }
    e->ime_apply(full, ss, se, cs, ce);
    ios::notify_dirty();
}

// What the keyboard looks like: the editor's input hints (Imh flags), its echo mode, its Return key.
- (void)applyTraits
{
    dil::TextInput* e = ios::g_ime_target;
    if (!e)
        return;
    const int h = e->input_method_hints;
    enum { Hidden = 0x1, Sensitive = 0x2, NoAutoUpper = 0x4, PreferNumbers = 0x8, PreferUpper = 0x10, PreferLower = 0x20,
           NoPredictive = 0x40, Date = 0x80, Time = 0x100, PreferLatin = 0x200, MultiLine = 0x400,
           Digits = 0x10000, Formatted = 0x20000, UpperOnly = 0x40000, LowerOnly = 0x80000, Dialable = 0x100000,
           Email = 0x200000, Url = 0x400000, LatinOnly = 0x800000 };
    UIKeyboardType kt = UIKeyboardTypeDefault;
    if (h & Digits) kt = UIKeyboardTypeNumberPad;
    else if (h & Formatted) kt = UIKeyboardTypeDecimalPad;
    else if (h & Dialable) kt = UIKeyboardTypePhonePad;
    else if (h & Email) kt = UIKeyboardTypeEmailAddress;
    else if (h & Url) kt = UIKeyboardTypeURL;
    else if (h & (Date | Time)) kt = UIKeyboardTypeNumbersAndPunctuation;
    else if (h & PreferNumbers) kt = UIKeyboardTypeNumbersAndPunctuation;
    else if (h & LatinOnly) kt = UIKeyboardTypeASCIICapable;
    const BOOL secure = (h & Hidden) || e->echo_mode == dil::TextInput::EchoMode::Password ||
                        e->echo_mode == dil::TextInput::EchoMode::PasswordEchoOnEdit;
    const BOOL multi = e->multi_line();
    // The Return key of a single line is Done, or Go for a URL, or Search; a TextEdit's is a line break.
    UIReturnKeyType rk = multi ? UIReturnKeyDefault : UIReturnKeyDone;
    if (!multi && (h & Url)) rk = UIReturnKeyGo;
    BOOL changed = kt != self.keyboardType || secure != self.secureTextEntry || rk != self.returnKeyType;
    self.keyboardType = kt;
    self.secureTextEntry = secure;
    self.returnKeyType = rk;
    self.autocorrectionType = (secure || (h & (NoPredictive | Sensitive | Email | Url | Digits))) ? UITextAutocorrectionTypeNo
                                                                                                  : UITextAutocorrectionTypeDefault;
    self.spellCheckingType = self.autocorrectionType == UITextAutocorrectionTypeNo ? UITextSpellCheckingTypeNo
                                                                                    : UITextSpellCheckingTypeDefault;
    self.autocapitalizationType = (h & (NoAutoUpper | Email | Url | Hidden | LowerOnly)) ? UITextAutocapitalizationTypeNone
                                : (h & UpperOnly) ? UITextAutocapitalizationTypeAllCharacters
                                : multi ? UITextAutocapitalizationTypeSentences : UITextAutocapitalizationTypeNone;
    // AutoFill (Q7): a hidden text is a password, an email address is a username.
    if (secure)
        self.textContentType = UITextContentTypePassword;
    else if (h & Email)
        self.textContentType = UITextContentTypeEmailAddress;
    else if (h & Url)
        self.textContentType = UITextContentTypeURL;
    else
        self.textContentType = nil;
    self.keyboardAppearance = ios::g_state.dark ? UIKeyboardAppearanceDark : UIKeyboardAppearanceLight;
    if (changed && self.isFirstResponder)
        [self reloadInputViews];
}

// ---- UIKeyInput ------------------------------------------------------------------------------

- (BOOL)hasText { return mText.length > 0; }

- (void)insertText:(NSString*)text
{
    dil::TextInput* e = ios::g_ime_target;
    if (!e)
        return;
    if ([text isEqualToString:@"\n"])
    {
        // Return: on a single line the editor's action (accepted, editing finished), on a TextEdit a line break.
        if (mMark.location != NSNotFound)
        {
            mMark = NSMakeRange(NSNotFound, 0);
            [self applyMirror];
        }
        if (!e->multi_line())
        {
            e->ime_action();
            ios::notify_dirty();
            return;
        }
    }
    NSRange r = mMark.location != NSNotFound ? mMark : mSel;
    [mText replaceCharactersInRange:r withString:text];
    mSel  = NSMakeRange(r.location + text.length, 0);
    mMark = NSMakeRange(NSNotFound, 0);
    [self applyMirror];
    [self syncMirrorFromEditor];
}

- (void)deleteBackward
{
    dil::TextInput* e = ios::g_ime_target;
    if (!e)
        return;
    NSRange r = mSel;
    if (mMark.location != NSNotFound && mMark.length > 0)
    {
        // Inside what is being composed: its last character.
        const NSRange last = [mText rangeOfComposedCharacterSequenceAtIndex:mMark.location + mMark.length - 1];
        r = last;
        mMark.length -= last.length;
        if (mMark.length == 0)
            mMark = NSMakeRange(NSNotFound, 0);
    }
    else if (r.length == 0)
    {
        if (r.location == 0)
            return;
        r = [mText rangeOfComposedCharacterSequenceAtIndex:r.location - 1];
    }
    [mText deleteCharactersInRange:r];
    mSel = NSMakeRange(r.location, 0);
    [self applyMirror];
    [self syncMirrorFromEditor];
}

// ---- UITextInput --------------------------------------------------------------------------------

- (UITextRange*)selectedTextRange
{
    return [DilTextRange of:NSMakeRange(std::min(mSel.location, mText.length), mSel.length)];
}

- (void)setSelectedTextRange:(UITextRange*)r
{
    if (!ios::g_ime_target)
        return;
    NSRange x = ((DilTextRange*)r).range;
    x.location = std::min(x.location, mText.length);
    x.length = std::min(x.length, mText.length - x.location);
    if (NSEqualRanges(x, mSel))
        return;
    mSel = x;
    [self applyMirror];
}

- (UITextRange*)markedTextRange
{
    return mMark.location == NSNotFound ? nil : [DilTextRange of:mMark];
}

- (UITextPosition*)beginningOfDocument { return [DilTextPosition at:0]; }
- (UITextPosition*)endOfDocument { return [DilTextPosition at:(NSInteger)mText.length]; }
- (id<UITextInputTokenizer>)tokenizer { return mTokenizer; }

- (NSString*)textInRange:(UITextRange*)r
{
    NSRange x = ((DilTextRange*)r).range;
    if (x.location > mText.length)
        return @"";
    x.length = std::min(x.length, mText.length - x.location);
    return [mText substringWithRange:x];
}

- (void)replaceRange:(UITextRange*)r withText:(NSString*)text
{
    NSRange x = ((DilTextRange*)r).range;
    x.location = std::min(x.location, mText.length);
    x.length = std::min(x.length, mText.length - x.location);
    [mText replaceCharactersInRange:x withString:text];
    // The selection and the composition move with what was replaced.
    auto shift = [&](NSUInteger& at) {
        if (at >= x.location + x.length)
            at = at - x.length + text.length;
        else if (at > x.location)
            at = x.location + text.length;
    };
    NSUInteger s0 = mSel.location, s1 = mSel.location + mSel.length;
    shift(s0);
    shift(s1);
    mSel = NSMakeRange(s0, s1 - s0);
    if (mMark.location != NSNotFound)
        mMark = NSMakeRange(NSNotFound, 0);
    [self applyMirror];
    [self syncMirrorFromEditor];
}

- (void)setMarkedText:(NSString*)text selectedRange:(NSRange)sel
{
    if (!ios::g_ime_target)
        return;
    if (!text.length)
    {
        [self unmarkText];
        return;
    }
    NSRange r = mMark.location != NSNotFound ? mMark : mSel;
    [mText replaceCharactersInRange:r withString:text];
    mMark = NSMakeRange(r.location, text.length);
    mSel  = NSMakeRange(r.location + std::min(sel.location, text.length), 0);
    if (sel.length)
        mSel.length = std::min(sel.length, text.length - std::min(sel.location, text.length));
    [self applyMirror];
}

- (void)unmarkText
{
    if (mMark.location == NSNotFound)
        return;
    mMark = NSMakeRange(NSNotFound, 0);
    [self applyMirror];
    [self syncMirrorFromEditor];
}

- (UITextRange*)textRangeFromPosition:(UITextPosition*)a toPosition:(UITextPosition*)b
{
    const NSInteger x = ((DilTextPosition*)a).offset, y = ((DilTextPosition*)b).offset;
    return [DilTextRange of:NSMakeRange((NSUInteger)std::min(x, y), (NSUInteger)labs(y - x))];
}

- (UITextPosition*)positionFromPosition:(UITextPosition*)p offset:(NSInteger)o
{
    const NSInteger v = ((DilTextPosition*)p).offset + o;
    if (v < 0 || v > (NSInteger)mText.length)
        return nil;
    return [DilTextPosition at:v];
}

- (UITextPosition*)positionFromPosition:(UITextPosition*)p inDirection:(UITextLayoutDirection)d offset:(NSInteger)o
{
    switch (d)
    {
    case UITextLayoutDirectionLeft:
    case UITextLayoutDirectionUp: return [self positionFromPosition:p offset:-o];
    default: return [self positionFromPosition:p offset:o];
    }
}

- (NSComparisonResult)comparePosition:(UITextPosition*)a toPosition:(UITextPosition*)b
{
    const NSInteger x = ((DilTextPosition*)a).offset, y = ((DilTextPosition*)b).offset;
    return x < y ? NSOrderedAscending : x > y ? NSOrderedDescending : NSOrderedSame;
}

- (NSInteger)offsetFromPosition:(UITextPosition*)a toPosition:(UITextPosition*)b
{
    return ((DilTextPosition*)b).offset - ((DilTextPosition*)a).offset;
}

- (UITextPosition*)positionWithinRange:(UITextRange*)r farthestInDirection:(UITextLayoutDirection)d
{
    return d == UITextLayoutDirectionLeft || d == UITextLayoutDirectionUp ? r.start : r.end;
}

- (UITextRange*)characterRangeByExtendingPosition:(UITextPosition*)p inDirection:(UITextLayoutDirection)d
{
    const NSInteger o = ((DilTextPosition*)p).offset;
    if (d == UITextLayoutDirectionLeft || d == UITextLayoutDirectionUp)
        return [DilTextRange of:NSMakeRange(0, (NSUInteger)o)];
    return [DilTextRange of:NSMakeRange((NSUInteger)o, mText.length - (NSUInteger)o)];
}

- (NSWritingDirection)baseWritingDirectionForPosition:(UITextPosition*)p inDirection:(UITextStorageDirection)d
{
    (void)p;
    (void)d;
    return NSWritingDirectionNatural;
}

- (void)setBaseWritingDirection:(NSWritingDirection)w forRange:(UITextRange*)r { (void)w; (void)r; }

// The caret, in this view's points: where the keyboard's candidate bar and the loupe go.
- (CGRect)caretRect
{
    dil::TextInput* e = ios::g_ime_target;
    const CGFloat s = [self pixelScale];
    if (!e)
        return CGRectMake(0, 0, 2, 16);
    const dil::Rect c = e->ime_caret_rect();
    return CGRectMake(c.x / s, c.y / s, 2, std::max<CGFloat>(1, c.h / s));
}

- (CGRect)firstRectForRange:(UITextRange*)r { (void)r; return [self caretRect]; }
- (CGRect)caretRectForPosition:(UITextPosition*)p { (void)p; return [self caretRect]; }
- (NSArray<UITextSelectionRect*>*)selectionRectsForRange:(UITextRange*)r { (void)r; return @[]; }
- (UITextPosition*)closestPositionToPoint:(CGPoint)p { (void)p; return [DilTextPosition at:(NSInteger)(mSel.location + mSel.length)]; }
- (UITextPosition*)closestPositionToPoint:(CGPoint)p withinRange:(UITextRange*)r { (void)p; return r.end; }
- (UITextRange*)characterRangeAtPoint:(CGPoint)p { (void)p; return [DilTextRange of:mSel]; }

@end

//=============================================================================
// The view controller
//=============================================================================

@interface DilViewController : UIViewController
@end

@implementation DilViewController

- (void)loadView
{
    const BOOL metal = ios::g_surface == ios::Surface::Metal;
    DilView* v = metal ? [[DilMetalView alloc] initWithFrame:UIScreen.mainScreen.bounds]
                       : [[DilGLView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    if (metal)
    {
        CAMetalLayer* l = (CAMetalLayer*)v.layer;
        l.device          = MTLCreateSystemDefaultDevice();
        l.pixelFormat     = MTLPixelFormatBGRA8Unorm;
        l.framebufferOnly = NO;   // read back for shots
        l.opaque          = YES;
        l.maximumDrawableCount = 3;
        l.allowsNextDrawableTimeout = YES;
    }
    else
    {
        CAEAGLLayer* l = (CAEAGLLayer*)v.layer;
        l.opaque = YES;
        l.drawableProperties = @{ kEAGLDrawablePropertyRetainedBacking : @NO,
                                  kEAGLDrawablePropertyColorFormat : kEAGLColorFormatRGBA8 };
    }
    self.view = v;
    ios::g_view = v;
}

- (BOOL)canBecomeFirstResponder { return YES; }

- (UIStatusBarStyle)preferredStatusBarStyle
{
    if (ios::g_status_manifest == 1) return UIStatusBarStyleLightContent;
    if (ios::g_status_manifest == 2) return UIStatusBarStyleDarkContent;
    return ios::g_status_dark_content ? UIStatusBarStyleLightContent : UIStatusBarStyleDarkContent;
}

- (BOOL)prefersStatusBarHidden { return ios::g_full_screen || ios::g_status_manifest == 3; }
- (BOOL)prefersHomeIndicatorAutoHidden { return ios::g_full_screen; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeNone; }

- (UIInterfaceOrientationMask)supportedInterfaceOrientations
{
    return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad ? UIInterfaceOrientationMaskAll
                                                                                  : UIInterfaceOrientationMaskAllButUpsideDown;
}

- (void)viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)c
{
    [super viewWillTransitionToSize:size withTransitionCoordinator:c];
    ios::g_state.in_animation = true;
    [c animateAlongsideTransition:nil completion:^(id<UIViewControllerTransitionCoordinatorContext> ctx) {
        (void)ctx;
        ios::g_state.in_animation = false;
        [ios::g_view updateMetrics];
    }];
}

// Hardware keys when no editor has the keyboard: the controller is first responder, so a shortcut or an arrow
// key reaches DIL without ever raising the software keyboard.
- (void)pressesBegan:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)e
{
    BOOL all = YES;
    for (UIPress* p in presses)
        all = [ios::g_view deliverPress:p down:YES] && all;
    if (!all)
        [super pressesBegan:presses withEvent:e];
}

- (void)pressesEnded:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)e
{
    BOOL all = YES;
    for (UIPress* p in presses)
        all = [ios::g_view deliverPress:p down:NO] && all;
    if (!all)
        [super pressesEnded:presses withEvent:e];
}

- (void)pressesCancelled:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)e
{
    [self pressesEnded:presses withEvent:e];
}

- (NSArray<UIKeyCommand*>*)keyCommands { return [ios::g_view keyCommands]; }

- (void)traitCollectionDidChange:(UITraitCollection*)prev
{
    [super traitCollectionDidChange:prev];
    if (ios::g_cb.appearance)
        ios::g_cb.appearance();
    ios::notify_dirty();
}

@end

//=============================================================================
// The system's look
//=============================================================================

namespace dil {
namespace desktop {
namespace ios {

float font_scale_of_category()
{
    // Q10: Large (the default) is 1.0; the seven standard sizes from 0.82 to 1.35; the five accessibility sizes
    // capped at 2.0, the cap Android's largest scale gives.
    NSString* c = UIApplication.sharedApplication.preferredContentSizeCategory;
    struct { NSString* const* name; float scale; } t[] = {
        { &UIContentSizeCategoryExtraSmall, 0.82f }, { &UIContentSizeCategorySmall, 0.88f },
        { &UIContentSizeCategoryMedium, 0.94f }, { &UIContentSizeCategoryLarge, 1.0f },
        { &UIContentSizeCategoryExtraLarge, 1.12f }, { &UIContentSizeCategoryExtraExtraLarge, 1.24f },
        { &UIContentSizeCategoryExtraExtraExtraLarge, 1.35f },
        { &UIContentSizeCategoryAccessibilityMedium, 1.6f }, { &UIContentSizeCategoryAccessibilityLarge, 1.75f },
        { &UIContentSizeCategoryAccessibilityExtraLarge, 1.85f },
        { &UIContentSizeCategoryAccessibilityExtraExtraLarge, 1.95f },
        { &UIContentSizeCategoryAccessibilityExtraExtraExtraLarge, 2.0f },
    };
    for (const auto& e : t)
        if ([c isEqualToString:*e.name])
            return e.scale;
    return 1.0f;
}

namespace {

void read_appearance()
{
    ViewState& s = g_state;
    UITraitCollection* tc = g_view ? g_view.traitCollection : UITraitCollection.currentTraitCollection;
    s.dark = tc.userInterfaceStyle == UIUserInterfaceStyleDark;
    s.font_scale = font_scale_of_category();
    NSString* fmt = [NSDateFormatter dateFormatFromTemplate:@"j" options:0 locale:NSLocale.currentLocale];
    s.clock_24h = fmt && [fmt rangeOfString:@"a"].location == NSNotFound;
    s.reduce_motion = UIAccessibilityIsReduceMotionEnabled();
}

} // namespace

void set_status_bar(bool dark_content_wanted, int manifest_choice)
{
    // The light-content style is for a dark app: `dark_content_wanted` is false when the app's window is dark.
    const bool light = !dark_content_wanted;
    if (g_status_dark_content == light && g_status_manifest == manifest_choice)
        return;
    g_status_dark_content = light;
    g_status_manifest     = manifest_choice;
    [g_vc setNeedsStatusBarAppearanceUpdate];
}

void set_full_screen(bool on)
{
    g_full_screen = on;
    dispatch_async(dispatch_get_main_queue(), ^{
        [g_vc setNeedsStatusBarAppearanceUpdate];
        [g_vc setNeedsUpdateOfHomeIndicatorAutoHidden];
    });
}

void set_keep_awake(bool on)
{
    g_keep_awake = on;
    dispatch_async(dispatch_get_main_queue(), ^{
        UIApplication.sharedApplication.idleTimerDisabled = on ? YES : NO;
    });
}

void haptic(int ms)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        // The weight follows the duration asked for (1..80 ms): a tick, a tap, a thump.
        const UIImpactFeedbackStyle style = ms <= 15 ? UIImpactFeedbackStyleLight
                                          : ms <= 40 ? UIImpactFeedbackStyleMedium : UIImpactFeedbackStyleHeavy;
        UIImpactFeedbackGenerator* g = [[UIImpactFeedbackGenerator alloc] initWithStyle:style];
        [g impactOccurred];
    });
}

bool clipboard_has_text() { return UIPasteboard.generalPasteboard.hasStrings; }

std::string clipboard_get()
{
    NSString* s = UIPasteboard.generalPasteboard.string;
    return s ? std::string(s.UTF8String ?: "") : std::string();
}

void clipboard_set(const std::string& text)
{
    UIPasteboard.generalPasteboard.string = ns(text);
}

bool open_url(const char* url)
{
    NSURL* u = [NSURL URLWithString:[NSString stringWithUTF8String:url ?: ""]];
    if (!u)
        return false;
    dispatch_async(dispatch_get_main_queue(), ^{
        [UIApplication.sharedApplication openURL:u options:@{} completionHandler:nil];
    });
    return true;
}

void dismiss_keyboard()
{
    [g_view resignFirstResponder];
}

void note_touch()
{
    if (g_view && g_ime_target && !g_view.isFirstResponder)
        g_view->wantKeyboard = YES;
}

bool test_text(const std::string& op)
{
    if (!g_view || !g_ime_target || op.empty())
        return false;
    NSString* arg = op.size() > 2 ? ns(op.substr(2)) : @"";
    switch (op[0])
    {
    case 't': [g_view insertText:arg]; break;
    case 'm': [g_view setMarkedText:arg selectedRange:NSMakeRange(arg.length, 0)]; break;
    case 'u': [g_view unmarkText]; break;
    case 'b': [g_view deleteBackward]; break;
    case 'r': [g_view insertText:@"\n"]; break;
    case 'd': [g_view resignFirstResponder]; break;   // the keyboard put away, the editor keeps its focus
    default: return false;
    }
    notify_dirty();
    return true;
}

void request_orientation(const char* which)
{
    UIWindowScene* ws = g_window.windowScene;
    if (!ws || !which)
        return;
    const std::string w = which;
    UIInterfaceOrientationMask m = w == "landscape" ? UIInterfaceOrientationMaskLandscape
                                 : w == "portrait" ? UIInterfaceOrientationMaskPortrait : UIInterfaceOrientationMaskAll;
    UIWindowSceneGeometryPreferencesIOS* p = [[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:m];
    // The block runs later: it keeps its own copy of the name, not the caller's pointer (review 2026-11-04).
    [ws requestGeometryUpdateWithPreferences:p errorHandler:^(NSError* e) {
        dil::log_error("dilapp", "orientation %s refused: %s", w.c_str(), e.localizedDescription.UTF8String);
    }];
}

bool switch_to_gl()
{
    if (g_surface == Surface::GL || !g_vc)
        return false;
    g_surface = Surface::GL;
    const CGRect f = g_window.bounds;
    g_view = nil;
    g_vc.view = nil;
    [g_vc loadViewIfNeeded];
    g_view.frame = f;
    g_window.rootViewController = g_vc;
    [g_window layoutIfNeeded];
    [g_view updateMetrics];
    return true;
}

// ---- the input method ------------------------------------------------------------------------

void install_ime_hooks()
{
    dil::desktop::ImeHooks h;
    h.show = [](dil::TextInput& e) {
        g_ime_target = &e;
        if (g_view)
            g_view->wantKeyboard = NO;
        dispatch_async(dispatch_get_main_queue(), ^{
            if (g_ime_target != &e || !g_view)
                return;
            [g_view->mText setString:@""];
            g_view->mMark = NSMakeRange(NSNotFound, 0);
            g_view->mSel  = NSMakeRange(0, 0);
            [g_view syncMirrorFromEditor];
            [g_view applyTraits];
            if (!g_view.isFirstResponder)
            {
                const BOOL ok = [g_view becomeFirstResponder];
                dil::log_info("dilapp", "an editor took focus: the keyboard %s", ok ? "is up" : "was refused");
            }
            else
                [g_view reloadInputViews];
        });
    };
    h.hide = [](dil::TextInput& e) {
        if (g_ime_target != &e)
            return;
        // Composition ends with the focus: what was being composed is dropped.
        e.set_preedit(std::u32string());
        g_ime_target = nullptr;
        if (g_view)
            g_view->wantKeyboard = NO;
        dispatch_async(dispatch_get_main_queue(), ^{
            if (g_ime_target || !g_view)
                return;
            g_view->mMark = NSMakeRange(NSNotFound, 0);
            [g_view resignFirstResponder];
            // The controller takes the hardware keys back.
            [g_vc becomeFirstResponder];
        });
    };
    h.poll = [](dil::TextInput& e) {
        if (g_ime_target != &e || !g_view)
            return;
        if (g_view->wantKeyboard)
        {
            g_view->wantKeyboard = NO;
            dispatch_async(dispatch_get_main_queue(), ^{
                if (g_ime_target == &e && !g_view.isFirstResponder)
                {
                    [g_view applyTraits];
                    const BOOL ok = [g_view becomeFirstResponder];
                    dil::log_info("dilapp", "the keyboard asked for again: %s", ok ? "up" : "refused");
                }
            });
        }
        [g_view syncMirrorFromEditor];
    };
    h.update = [](dil::TextInput& e, bool) {
        if (g_ime_target != &e || !g_view)
            return;
        // The editor wins over what the input method sent before: composing is over.
        g_view->mMark = NSMakeRange(NSNotFound, 0);
        [g_view syncMirrorFromEditor];
    };
    dil::desktop::set_ime_hooks(h);
}

} // namespace ios
} // namespace desktop
} // namespace dil

//=============================================================================
// The application and its scene
//=============================================================================

@interface DilAppDelegate : UIResponder <UIApplicationDelegate>
@end

@interface DilSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow* window;
@end

namespace {

void deliver_urls(NSSet<UIOpenURLContext*>* contexts)
{
    std::vector<std::string> paths;
    for (UIOpenURLContext* c in contexts)
    {
        NSURL* u = c.URL;
        if (!u.isFileURL)
        {
            // A link the app was opened with: handed to the app as it is.
            const std::string link(u.absoluteString.UTF8String ?: "");
            if (ios::g_cb.open_url)
                ios::g_cb.open_url(link);
            else
                paths.push_back(link);
            continue;
        }
        // A file from another app (Files, a share): inside the sandbox only once copied there.
        const BOOL scoped = [u startAccessingSecurityScopedResource];
        NSString* dir = [NSTemporaryDirectory() stringByAppendingPathComponent:@"Inbox-dil"];
        [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        NSString* to = [dir stringByAppendingPathComponent:u.lastPathComponent];
        [NSFileManager.defaultManager removeItemAtPath:to error:nil];
        NSError* err = nil;
        if ([NSFileManager.defaultManager copyItemAtURL:u toURL:[NSURL fileURLWithPath:to] error:&err])
            paths.push_back(std::string(to.fileSystemRepresentation));
        else
            dil::log_error("dilapp", "a file opened with the app could not be copied: %s", err.localizedDescription.UTF8String);
        if (scoped)
            [u stopAccessingSecurityScopedResource];
    }
    if (!paths.empty() && ios::g_cb.open_files)
        ios::g_cb.open_files(paths);
}

} // namespace

@implementation DilAppDelegate

- (BOOL)application:(UIApplication*)app didFinishLaunchingWithOptions:(NSDictionary*)o
{
    (void)app;
    (void)o;
    return YES;
}

- (UISceneConfiguration*)application:(UIApplication*)app configurationForConnectingSceneSession:(UISceneSession*)s options:(UISceneConnectionOptions*)o
{
    (void)app;
    (void)o;
    UISceneConfiguration* c = [[UISceneConfiguration alloc] initWithName:@"Default" sessionRole:s.role];
    c.delegateClass = [DilSceneDelegate class];
    return c;
}

- (void)applicationDidReceiveMemoryWarning:(UIApplication*)app
{
    (void)app;
    if (ios::g_cb.low_memory)
        ios::g_cb.low_memory();
    ios::notify_dirty();
}

@end

@implementation DilSceneDelegate

- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options
{
    (void)session;
    if (![scene isKindOfClass:[UIWindowScene class]])
        return;
    UIWindowScene* ws = (UIWindowScene*)scene;
    // Metal when there is a device and nothing asks for GL; EAGL otherwise (decision 7).
    ios::g_surface = (ios::g_preferred == ios::Surface::Metal && MTLCreateSystemDefaultDevice() != nil)
                         ? ios::Surface::Metal : ios::Surface::GL;
    self.window = [[UIWindow alloc] initWithWindowScene:ws];
    ios::g_window = self.window;
    ios::g_vc = [[DilViewController alloc] init];
    self.window.rootViewController = ios::g_vc;
    self.window.backgroundColor = UIColor.blackColor;
    [self.window makeKeyAndVisible];
    [self.window layoutIfNeeded];
    ios::ViewState& s = ios::g_state;
    s.scene = true;
    [ios::g_view updateMetrics];
    ios::read_appearance();
    // iOS keeps the screen as it is for the first frame; the host builds the backend and draws.
    if (ios::g_cb.scene_ready && !ios::g_cb.scene_ready())
    {
        dil::log_error("dilapp", "the graphics backend could not start");
        exit(1);
    }
    [ios::g_vc becomeFirstResponder];
    if (options.URLContexts.count)
        deliver_urls(options.URLContexts);
    // A Universal Link that launched the app.
    for (NSUserActivity* a in options.userActivities)
        [self scene:scene continueUserActivity:a];
    ios::loop::request();
}

// A Universal Link (dil_app LINKS https://..., the associated domains): the
// system hands it over as a browsing activity rather than a URL.
- (void)scene:(UIScene*)scene continueUserActivity:(NSUserActivity*)activity
{
    (void)scene;
    if (![activity.activityType isEqualToString:NSUserActivityTypeBrowsingWeb] || !activity.webpageURL)
        return;
    if (ios::g_cb.open_url)
        ios::g_cb.open_url(std::string(activity.webpageURL.absoluteString.UTF8String ?: ""));
    ios::notify_dirty();
}

- (void)scene:(UIScene*)scene openURLContexts:(NSSet<UIOpenURLContext*>*)contexts
{
    (void)scene;
    deliver_urls(contexts);
    ios::notify_dirty();
}

- (void)sceneDidBecomeActive:(UIScene*)s
{
    (void)s;
    ios::g_state.life = ios::Life::Active;
    if (ios::g_cb.life)
        ios::g_cb.life(ios::Life::Active);
    ios::notify_dirty();
}

- (void)sceneWillResignActive:(UIScene*)s
{
    (void)s;
    ios::g_state.life = ios::Life::Inactive;
    if (ios::g_cb.life)
        ios::g_cb.life(ios::Life::Inactive);
}

- (void)sceneWillEnterForeground:(UIScene*)s
{
    (void)s;
    ios::g_state.life = ios::Life::Inactive;
    if (ios::g_cb.life)
        ios::g_cb.life(ios::Life::Inactive);
    ios::notify_dirty();
}

- (void)sceneDidEnterBackground:(UIScene*)s
{
    (void)s;
    // No GPU work from here on: iOS kills an app that touches the GPU in the background (decision: lifecycle).
    ios::g_state.life = ios::Life::Background;
    if (ios::g_cb.life)
        ios::g_cb.life(ios::Life::Background);
}

@end

namespace dil {
namespace desktop {
namespace ios {

int run(int argc, char** argv, const Callbacks& cb, Surface preferred)
{
    g_cb        = cb;
    g_preferred = preferred;
    // The observers of the system's look, once.
    NSNotificationCenter* nc = NSNotificationCenter.defaultCenter;
    auto changed = ^(NSNotification*) {
        read_appearance();
        if (g_cb.appearance)
            g_cb.appearance();
        notify_dirty();
    };
    [nc addObserverForName:UIContentSizeCategoryDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:changed];
    [nc addObserverForName:NSCurrentLocaleDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:changed];
    [nc addObserverForName:UIApplicationSignificantTimeChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:changed];
    [nc addObserverForName:UIAccessibilityReduceMotionStatusDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:changed];
    @autoreleasepool
    {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([DilAppDelegate class]));
    }
}

} // namespace ios
} // namespace desktop
} // namespace dil
