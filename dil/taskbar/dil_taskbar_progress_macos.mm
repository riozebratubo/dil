// dil::taskbar_progress on macOS: the Dock tile, drawn by DIL (see
// dil_taskbar_progress.h). Written without a Mac to try it on, as the other
// Cocoa parts of DIL were: check it before relying on it.
//
// macOS has no progress bar of its own for the Dock, so the tile's content
// view is replaced while a bar is up: the app's icon, and over its foot a
// rounded track with the bar in it -- the system's accent colour, yellow while
// paused, red for an error. Indeterminate is a segment sliding across the
// track, redrawn by a timer (about 12 a second) that runs only while it shows.
// end() puts the plain icon back (contentView nil).
//
// One icon for the app: `w` is not looked at, and the last change made to any
// window is what shows. Built with ARC (dil_macos.cmake).

#include "dil/taskbar/dil_taskbar_progress_backend.h"

#import <Cocoa/Cocoa.h>

using dil::taskbar_progress::detail::Mode;
using dil::taskbar_progress::detail::State;

@interface DilDockProgressView : NSView
@property(nonatomic) Mode   mode;
@property(nonatomic) double value;   // 0..100
@property(nonatomic) double phase;   // 0..1, the indeterminate segment's place
@end

@implementation DilDockProgressView

- (void)drawRect:(NSRect)dirty
{
    (void)dirty;
    const NSRect b = self.bounds;
    if (NSImage* icon = [NSApp applicationIconImage])
        [icon drawInRect:b fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1.0];
    if (self.mode == Mode::None)
        return;

    // The track: across the icon's foot, inset as Finder's copy bar is.
    const CGFloat h      = b.size.height * 0.13;
    const CGFloat inset  = b.size.width * 0.10;
    const NSRect  track  = NSMakeRect(b.origin.x + inset, b.origin.y + b.size.height * 0.08,
                                      b.size.width - 2 * inset, h);
    const CGFloat radius = h / 2;

    [[NSColor colorWithCalibratedWhite:0.0 alpha:0.55] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:track xRadius:radius yRadius:radius] fill];

    NSColor* colour = nil;
    if (self.mode == Mode::Error)
        colour = [NSColor systemRedColor];
    else if (self.mode == Mode::Paused)
        colour = [NSColor systemYellowColor];
    else if (@available(macOS 10.14, *))
        colour = [NSColor controlAccentColor];
    else
        colour = [NSColor systemBlueColor];

    const NSRect inner = NSInsetRect(track, 1.5, 1.5);
    const CGFloat ir   = inner.size.height / 2;
    NSRect bar = inner;
    if (self.mode == Mode::Indeterminate)
    {
        // A third of the track, sliding from just outside its left end to
        // just outside its right one, clipped to the track.
        const CGFloat seg = inner.size.width / 3;
        bar.origin.x   = inner.origin.x - seg + (inner.size.width + seg) * self.phase;
        bar.size.width = seg;
        [NSGraphicsContext saveGraphicsState];
        [[NSBezierPath bezierPathWithRoundedRect:inner xRadius:ir yRadius:ir] addClip];
        [colour setFill];
        [[NSBezierPath bezierPathWithRoundedRect:bar xRadius:ir yRadius:ir] fill];
        [NSGraphicsContext restoreGraphicsState];
        return;
    }
    const double v = self.value < 0 ? 0 : self.value > 100 ? 100 : self.value;
    bar.size.width = inner.size.width * (CGFloat)(v / 100.0);
    if (bar.size.width <= 0)
        return;
    // Narrower than its height, a rounded rectangle would bulge past its own
    // ends: the round ends are kept, clipped to the track.
    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRoundedRect:inner xRadius:ir yRadius:ir] addClip];
    [colour setFill];
    [[NSBezierPath bezierPathWithRoundedRect:bar xRadius:ir yRadius:ir] fill];
    [NSGraphicsContext restoreGraphicsState];
}

@end

namespace dil {
namespace taskbar_progress {
namespace detail {

namespace {

DilDockProgressView* g_view  = nil;
NSTimer*             g_timer = nil;
CFAbsoluteTime       g_t0    = 0;

constexpr double kCycleSeconds = 1.4;    // one pass of the indeterminate segment
constexpr double kTickSeconds  = 1.0 / 12.0;

void stop_timer()
{
    [g_timer invalidate];
    g_timer = nil;
}

void start_timer()
{
    if (g_timer)
        return;
    g_t0    = CFAbsoluteTimeGetCurrent();
    g_timer = [NSTimer timerWithTimeInterval:kTickSeconds
                                     repeats:YES
                                       block:^(NSTimer*) {
                                           if (!g_view)
                                               return;
                                           const double t = (CFAbsoluteTimeGetCurrent() - g_t0) / kCycleSeconds;
                                           g_view.phase   = t - (double)(long long)t;
                                           [g_view setNeedsDisplay:YES];
                                           [[NSApp dockTile] display];
                                       }];
    // Common modes: it goes on while a menu is open or a window is dragged.
    [[NSRunLoop mainRunLoop] addTimer:g_timer forMode:NSRunLoopCommonModes];
}

} // namespace

bool available() { return true; }

void apply(const WindowState*, const State& s)
{
    NSDockTile* tile = [NSApp dockTile];
    if (!tile)
        return;
    if (s.mode == Mode::None)
    {
        stop_timer();
        g_view           = nil;
        tile.contentView = nil;
        [tile display];
        return;
    }
    if (!g_view)
    {
        const NSSize sz = tile.size;
        g_view          = [[DilDockProgressView alloc] initWithFrame:NSMakeRect(0, 0, sz.width, sz.height)];
    }
    g_view.mode  = s.mode;
    g_view.value = s.value;
    if (tile.contentView != g_view)
        tile.contentView = g_view;
    if (s.mode == Mode::Indeterminate)
        start_timer();
    else
        stop_timer();
    [g_view setNeedsDisplay:YES];
    [tile display];
}

void forget(const WindowState*) {}

} // namespace detail
} // namespace taskbar_progress
} // namespace dil
