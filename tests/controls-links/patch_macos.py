"""On macOS: links from openURLs and drops onto the main
view. Kept as the record of the edit; run once from the repo root. Not
compiled here (no Mac): the next Mac build is owed."""
import sys

def patch(path, pairs):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        if s.count(a) != 1:
            sys.exit(f'{path}: {s.count(a)} matches for {a[:70]!r}')
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8', newline='').write(s)

patch('dil/support/macos/dil_desktop_cocoa.h', [
('''    // Finder (or `open`) asked the app to open these files: at launch or while it runs.
    void (*open_files)(const std::vector<std::string>& paths) = nullptr;
''', '''    // Finder (or `open`) asked the app to open these files: at launch or while it runs.
    void (*open_files)(const std::vector<std::string>& paths) = nullptr;
    // ...or a link in one of the app's schemes (dil_app LINKS, CFBundleURLTypes): `open myapp:x`.
    void (*open_url)(const std::string& url) = nullptr;
'''),
])

patch('dil/support/macos/dil_desktop_cocoa.mm', [
('''    std::vector<std::string> paths;
    for (NSURL* u in urls)
        if (u.isFileURL)
            paths.push_back(mac::utf8(u.path));
    if (mac::g_cb.open_files && !paths.empty())
        mac::g_cb.open_files(paths);
    mac::loop::request();''', '''    std::vector<std::string> paths;
    for (NSURL* u in urls)
        if (u.isFileURL)
            paths.push_back(mac::utf8(u.path));
        else if (mac::g_cb.open_url)
            mac::g_cb.open_url(mac::utf8(u.absoluteString));
    if (mac::g_cb.open_files && !paths.empty())
        mac::g_cb.open_files(paths);
    mac::loop::request();'''),
('''    v.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
    return v;
}
''', '''    v.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
    // Files and text dragged in from other apps, onto a DropArea:
    // the main window's, whose px are the screen's DropAreas are laid out in.
    if (main && !popup)
        [v registerForDraggedTypes:@[ NSPasteboardTypeFileURL, NSPasteboardTypeString ]];
    return v;
}
'''),
('''@implementation DilView

- (BOOL)isFlipped { return YES; }
''', '''@implementation DilView

- (BOOL)isFlipped { return YES; }

// ---- drags from other apps (NSDraggingDestination) ---------------------------
// What the drag carries is read at the drop; while it hovers, only where it is.

- (dil::Vec2)dragPoint:(id<NSDraggingInfo>)info
{
    const NSPoint p = [self convertPoint:info.draggingLocation fromView:nil];
    return dil::Vec2(mac::to_px(self, p.x), mac::to_px(self, p.y));
}

- (NSDragOperation)dragVerdict:(id<NSDraggingInfo>)info
{
    mac::loop::request();
    return dil::external_drag_over([self dragPoint:info]) ? NSDragOperationCopy : NSDragOperationNone;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info
{
    dil::external_drag_enter([self dragPoint:info]);
    return [self dragVerdict:info];
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info
{
    dil::external_drag_move([self dragPoint:info]);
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
    const BOOL took = dil::external_drag_drop([self dragPoint:info], files, text) ? YES : NO;
    mac::loop::request();
    return took;
}
'''),
])

patch('dil/app/dil_app_macos.mm', [
('''        cb.should_quit = []() -> bool {''', '''#if DIL_INBOUND
        // A link in one of the app's schemes (dil_app LINKS): before the first
        // frame it is the one that started the app.
        cb.open_url = [](const std::string& url) {
            dil::platform::deliver_link(url, !(g_loop && g_loop->first_shown));
            if (g_loop)
                g_loop->dirty = true;
            mac::activate_app();
        };
#endif
        cb.should_quit = []() -> bool {'''),
])
print('patched')
