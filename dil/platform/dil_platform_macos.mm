// dil::platform on the Mac: see dil_platform_macos.h.

#include "dil/platform/dil_platform_macos.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_menubar.h"
#include "dil/runtime/dil_pick.h"
#include "dil/runtime/dil_screen.h"
#include "dil/support/macos/dil_desktop_cocoa.h"

#import <AppKit/AppKit.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <Security/Security.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

namespace dil {
namespace platform {
namespace macos {

namespace {

dil::desktop::mac::Display* g_display = nullptr;

NSWindow* main_window() { return g_display ? (__bridge NSWindow*)g_display->ns_window() : nil; }
NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
std::string utf8(NSString* s) { return s ? std::string(s.fileSystemRepresentation ?: "") : std::string(); }

//-----------------------------------------------------------------------------
// Pickers
//-----------------------------------------------------------------------------

// "*.zip", "*.tar.gz" -> the extensions a panel filters by; empty when a filter allows everything.
NSArray<UTType*>* types_of(const std::vector<FileFilter>& filters)
{
    NSMutableArray<UTType*>* out = [NSMutableArray array];
    for (const FileFilter& f : filters)
        for (const std::string& p : f.patterns)
        {
            if (p == "*" || p == "*.*")
                return nil;
            const size_t dot = p.rfind('.');
            if (dot == std::string::npos)
                continue;
            if (UTType* t = [UTType typeWithFilenameExtension:ns(p.substr(dot + 1))])
                [out addObject:t];
        }
    return out.count ? out : nil;
}

bool hook_open(const OpenRequest& q, PickDone done)
{
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.canChooseFiles = YES;
    p.canChooseDirectories = NO;
    p.allowsMultipleSelection = NO;
    if (!q.title.empty())
        p.message = ns(q.title);
    if (!q.start_dir.empty())
        p.directoryURL = [NSURL fileURLWithPath:ns(q.start_dir) isDirectory:YES];
    if (NSArray<UTType*>* t = types_of(q.filters))
        p.allowedContentTypes = t;
    const std::string dest = q.dest_path;
    void (^finish)(NSModalResponse) = ^(NSModalResponse r) {
        PickResult res;
        if (r == NSModalResponseOK && p.URL)
        {
            const std::string chosen = utf8(p.URL.path);
            res.name = utf8(p.URL.lastPathComponent);
            if (dest.empty())
            {
                res.ok   = true;
                res.path = chosen;
            }
            else
            {
                NSError* err = nil;
                NSString* to = ns(dest);
                [NSFileManager.defaultManager removeItemAtPath:to error:nil];
                [NSFileManager.defaultManager createDirectoryAtPath:to.stringByDeletingLastPathComponent
                                        withIntermediateDirectories:YES attributes:nil error:nil];
                res.ok = [NSFileManager.defaultManager copyItemAtPath:p.URL.path toPath:to error:&err];
                res.path = res.ok ? dest : std::string();
                if (!res.ok)
                    res.error = utf8(err.localizedDescription);
            }
        }
        dil::post([done, res]() { done(res); });
    };
    if (NSWindow* w = main_window())
        [p beginSheetModalForWindow:w completionHandler:finish];
    else
        finish([p runModal]);
    return true;
}

bool hook_save(const SaveRequest& q, PickDone done)
{
    NSSavePanel* p = [NSSavePanel savePanel];
    if (!q.title.empty())
        p.message = ns(q.title);
    if (!q.start_dir.empty())
        p.directoryURL = [NSURL fileURLWithPath:ns(q.start_dir) isDirectory:YES];
    if (!q.suggested_name.empty())
        p.nameFieldStringValue = ns(q.suggested_name);
    if (NSArray<UTType*>* t = types_of(q.filters))
        p.allowedContentTypes = t;
    p.canCreateDirectories = YES;
    const std::string src = q.source_path;
    void (^finish)(NSModalResponse) = ^(NSModalResponse r) {
        PickResult res;
        if (r == NSModalResponseOK && p.URL)
        {
            NSError* err = nil;
            [NSFileManager.defaultManager removeItemAtURL:p.URL error:nil];
            res.ok = src.empty() || [NSFileManager.defaultManager copyItemAtPath:ns(src) toPath:p.URL.path error:&err];
            res.path = res.ok ? utf8(p.URL.path) : std::string();
            res.name = utf8(p.URL.lastPathComponent);
            if (!res.ok)
                res.error = utf8(err.localizedDescription);
        }
        dil::post([done, res]() { done(res); });
    };
    if (NSWindow* w = main_window())
        [p beginSheetModalForWindow:w completionHandler:finish];
    else
        finish([p runModal]);
    return true;
}

//-----------------------------------------------------------------------------
// Share: the system's picker beside the window, Reveal in Finder if that cannot show
//-----------------------------------------------------------------------------

bool hook_share(const std::string& path, const std::string& mime, const std::string& title)
{
    (void)mime;
    (void)title;
    NSURL* url = [NSURL fileURLWithPath:ns(path)];
    NSWindow* w = main_window();
    NSView* v = w.contentView;
    if (v)
    {
        NSSharingServicePicker* picker = [[NSSharingServicePicker alloc] initWithItems:@[ url ]];
        const NSRect b = v.bounds;
        // Under the middle of the window's top, where a toolbar's share button would be.
        const NSRect at = NSMakeRect(NSMidX(b) - 1, v.isFlipped ? 0 : NSMaxY(b) - 1, 2, 1);
        [picker showRelativeToRect:at ofView:v preferredEdge:NSRectEdgeMinY];
        return true;
    }
    [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[ url ]];
    return true;
}

//-----------------------------------------------------------------------------
// Folders (StandardLocation numbers)
//-----------------------------------------------------------------------------

std::vector<std::string> hook_locations(int kind)
{
    NSSearchPathDirectory d;
    switch (kind)
    {
    case 0:  d = NSDesktopDirectory; break;
    case 1:  d = NSDocumentDirectory; break;
    case 3:  d = NSApplicationDirectory; break;
    case 4:  d = NSMusicDirectory; break;
    case 5:  d = NSMoviesDirectory; break;
    case 6:  d = NSPicturesDirectory; break;
    case 8:  return { utf8(NSHomeDirectory()) };
    case 7:  return { utf8(NSTemporaryDirectory()) };
    case 2:  return { utf8([NSHomeDirectory() stringByAppendingPathComponent:@"Library/Fonts"]), "/Library/Fonts",
                      "/System/Library/Fonts" };
    case 14: d = NSDownloadsDirectory; break;
    case 9: case 17: return { files_dir() };
    case 10: return { cache_dir() };
    case 11: d = NSApplicationSupportDirectory; break;
    case 15: d = NSCachesDirectory; break;
    case 13: case 16: case 18:
        return { utf8([NSHomeDirectory() stringByAppendingPathComponent:@"Library/Preferences"]) };
    default: return {};
    }
    std::vector<std::string> out;
    for (NSString* p in NSSearchPathForDirectoriesInDomains(d, NSUserDomainMask, YES))
        out.push_back(utf8(p));
    return out;
}

//-----------------------------------------------------------------------------
// The camera: an AVFoundation one-shot
//-----------------------------------------------------------------------------

std::atomic<bool> g_capturing{ false };

} // namespace
} // namespace macos
} // namespace platform
} // namespace dil

@interface DilFrameGrabber : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
{
@public
    std::vector<uint8_t> rgba;
    int w, h;
    double first;
    int frames;
    dispatch_semaphore_t done;
}
@end

@implementation DilFrameGrabber
- (void)captureOutput:(AVCaptureOutput*)o didOutputSampleBuffer:(CMSampleBufferRef)sb fromConnection:(AVCaptureConnection*)c
{
    (void)o;
    (void)c;
    if (!done)
        return;
    CVImageBufferRef img = CMSampleBufferGetImageBuffer(sb);
    if (!img)
        return;
    const double now = CACurrentMediaTime();
    if (first == 0.0)
        first = now;
    ++frames;
    // A second of frames for the exposure to settle (twenty at most); the last is the picture.
    if (now - first < 0.9 && frames < 20)
        return;
    CVPixelBufferLockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    const size_t W = CVPixelBufferGetWidth(img), H = CVPixelBufferGetHeight(img);
    const size_t row = CVPixelBufferGetBytesPerRow(img);
    const uint8_t* base = (const uint8_t*)CVPixelBufferGetBaseAddress(img);
    rgba.resize(W * H * 4);
    for (size_t y = 0; y < H; ++y)
    {
        const uint8_t* s = base + y * row;
        uint8_t* d = &rgba[y * W * 4];
        for (size_t x = 0; x < W; ++x)
        {
            d[x * 4 + 0] = s[x * 4 + 2];   // BGRA -> RGBA
            d[x * 4 + 1] = s[x * 4 + 1];
            d[x * 4 + 2] = s[x * 4 + 0];
            d[x * 4 + 3] = 255;
        }
    }
    CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    w = (int)W;
    h = (int)H;
    dispatch_semaphore_t s = done;
    done = nil;
    dispatch_semaphore_signal(s);
}
@end

namespace dil {
namespace platform {
namespace macos {
namespace {

bool capture_frame(std::vector<uint8_t>& rgba, int& w, int& h, std::string& error)
{
    AVCaptureDevice* dev = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
    if (!dev)
    {
        error = "there is no camera";
        return false;
    }
    NSError* err = nil;
    AVCaptureDeviceInput* in = [AVCaptureDeviceInput deviceInputWithDevice:dev error:&err];
    if (!in)
    {
        error = "the camera could not be opened (is it in use, or blocked in System Settings > Privacy & Security > Camera?)";
        return false;
    }
    AVCaptureSession* session = [[AVCaptureSession alloc] init];
    session.sessionPreset = AVCaptureSessionPresetHigh;
    AVCaptureVideoDataOutput* out = [[AVCaptureVideoDataOutput alloc] init];
    out.videoSettings = @{ (__bridge NSString*)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA) };
    DilFrameGrabber* g = [[DilFrameGrabber alloc] init];
    g->done = dispatch_semaphore_create(0);
    dispatch_semaphore_t wait = g->done;
    dispatch_queue_t q = dispatch_queue_create("dil.camera", DISPATCH_QUEUE_SERIAL);
    [out setSampleBufferDelegate:g queue:q];
    if (![session canAddInput:in] || ![session canAddOutput:out])
    {
        error = "the camera could not be set up";
        return false;
    }
    [session addInput:in];
    [session addOutput:out];
    [session startRunning];
    const bool got = dispatch_semaphore_wait(wait, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) == 0;
    [session stopRunning];
    [out setSampleBufferDelegate:nil queue:nil];
    dispatch_sync(q, ^{});
    if (!got || g->rgba.empty())
    {
        error = "the camera gave no picture";
        return false;
    }
    rgba.swap(g->rgba);
    w = g->w;
    h = g->h;
    return true;
}

void capture_to(const std::string& full, PickDone done)
{
    std::thread([full, done]() {
        std::vector<uint8_t> rgba;
        int w = 0, h = 0;
        std::string error;
        bool ok = false;
        @autoreleasepool
        {
            ok = capture_frame(rgba, w, h, error);
        }
        if (ok)
        {
            NSString* dir = ns(full).stringByDeletingLastPathComponent;
            [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
            ok = dil::write_image_file(full, rgba.data(), w, h, 90);
            if (!ok)
                error = "the picture could not be written";
        }
        dil::post([done, ok, full, error]() {
            PickResult r;
            r.ok    = ok;
            r.path  = ok ? full : std::string();
            r.name  = ok ? full.substr(full.find_last_of('/') + 1) : std::string();
            r.error = ok ? std::string() : error;
            g_capturing.store(false);
            done(r);
        });
    }).detach();
}

bool hook_photo(const std::string& path_under_files_dir, PickDone done)
{
    if (path_under_files_dir.empty() || path_under_files_dir.find("..") != std::string::npos)
        return false;
    // Without its usage string TCC kills the app on first use: say so instead.
    if (![NSBundle.mainBundle objectForInfoDictionaryKey:@"NSCameraUsageDescription"])
    {
        dil::log_error("dil", "the camera needs a usage string: MacManifest.json \"usage\": { \"camera\": \"...\" }");
        return false;
    }
    if (g_capturing.exchange(true))
        return false;
    const std::string full = files_dir() + "/" + path_under_files_dir;
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo completionHandler:^(BOOL granted) {
        if (granted)
        {
            capture_to(full, done);
            return;
        }
        dil::post([done]() {
            PickResult r;
            r.error = "the camera is not allowed (System Settings > Privacy & Security > Camera)";
            g_capturing.store(false);
            done(r);
        });
    }];
    return true;
}

//-----------------------------------------------------------------------------
// Permissions: TCC (Q14)
//-----------------------------------------------------------------------------

enum class Tcc { None, Camera, Microphone, Bluetooth };

Tcc tcc_of(const std::string& name)
{
    if (name == "android.permission.CAMERA")
        return Tcc::Camera;
    if (name == "android.permission.RECORD_AUDIO")
        return Tcc::Microphone;
    if (name.find("BLUETOOTH") != std::string::npos)
        return Tcc::Bluetooth;
    return Tcc::None;
}

bool hook_has(const char* name)
{
    switch (tcc_of(name ? name : ""))
    {
    case Tcc::Camera:
        return [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo] == AVAuthorizationStatusAuthorized;
    case Tcc::Microphone:
        return [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] == AVAuthorizationStatusAuthorized;
    case Tcc::Bluetooth:
        return CBManager.authorization == CBManagerAuthorizationAllowedAlways;
    case Tcc::None:
        return true;
    }
    return true;
}

CBCentralManager* g_bt_prompt = nil;   // made once to ask: CoreBluetooth prompts when a manager first exists

void hook_request(const std::string* names, int count)
{
    for (int i = 0; i < count; ++i)
    {
        switch (tcc_of(names[i]))
        {
        case Tcc::Camera:
        case Tcc::Microphone:
        {
            NSString* key = tcc_of(names[i]) == Tcc::Camera ? @"NSCameraUsageDescription" : @"NSMicrophoneUsageDescription";
            if (![NSBundle.mainBundle objectForInfoDictionaryKey:key])
            {
                dil::log_error("dil", "%s needs its usage string in MacManifest.json \"usage\"", names[i].c_str());
                break;
            }
            [AVCaptureDevice requestAccessForMediaType:tcc_of(names[i]) == Tcc::Camera ? AVMediaTypeVideo : AVMediaTypeAudio
                                     completionHandler:^(BOOL) { dil::post([] { permissions_changed(); }); }];
            break;
        }
        case Tcc::Bluetooth:
            if (![NSBundle.mainBundle objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"])
            {
                dil::log_error("dil", "Bluetooth needs its usage string in MacManifest.json \"usage\"");
                break;
            }
            if (!g_bt_prompt && CBManager.authorization == CBManagerAuthorizationNotDetermined)
                g_bt_prompt = [[CBCentralManager alloc] initWithDelegate:nil queue:nil
                                                                 options:@{ CBCentralManagerOptionShowPowerAlertKey : @NO }];
            // The answer comes when the app is active again (the host bumps the version on every return).
            dil::after(1500, [] { permissions_changed(); });
            break;
        case Tcc::None:
            break;
        }
    }
    dil::post([] { permissions_changed(); });
}

} // namespace

void install(dil::desktop::mac::Display* display, bool native_menus)
{
    g_display = display;
    set_pick_hooks(&hook_open, &hook_save, &hook_photo);
    set_share_hook(&hook_share);
    set_standard_locations_hook(&hook_locations);
    set_permission_hooks(&hook_has, &hook_request);
    // A declared MenuBar goes to the screen's menu bar, not the window (decision 10).
    dil::menubar::set_native(native_menus);
}

} // namespace macos
} // namespace platform

//-----------------------------------------------------------------------------
// dil::secret on the Keychain
//-----------------------------------------------------------------------------
//
// The secret is a generic password in the login keychain under {service: the bundle id, account:
// "<key_name>:<random id>"}; the blob handed back is "kc1:<id>", useless without the keychain -- the shape of the
// Linux Secret Service store.

namespace secret {

namespace {

NSString* service() { return [NSString stringWithUTF8String:platform::app_id().c_str()] ?: @"dil"; }

NSString* account(const std::string& key_name, const std::string& id)
{
    return [NSString stringWithUTF8String:(key_name + ":" + id).c_str()] ?: @"";
}

} // namespace

bool macos_available() { return true; }

bool macos_seal(const std::string& key_name, const std::string& plain, std::string& sealed)
{
    uint8_t raw[16];
    if (SecRandomCopyBytes(kSecRandomDefault, sizeof raw, raw) != errSecSuccess)
        return false;
    static const char* hex = "0123456789abcdef";
    std::string id;
    for (uint8_t b : raw)
    {
        id.push_back(hex[b >> 4]);
        id.push_back(hex[b & 15]);
    }
    NSDictionary* add = @{
        (__bridge ::id)kSecClass : (__bridge ::id)kSecClassGenericPassword,
        (__bridge ::id)kSecAttrService : service(),
        (__bridge ::id)kSecAttrAccount : account(key_name, id),
        (__bridge ::id)kSecValueData : [NSData dataWithBytes:plain.data() length:plain.size()],
        (__bridge ::id)kSecAttrAccessible : (__bridge ::id)kSecAttrAccessibleAfterFirstUnlock,
    };
    if (SecItemAdd((__bridge CFDictionaryRef)add, nullptr) != errSecSuccess)
        return false;
    sealed = "kc1:" + id;

    // A seal replaces what this key_name held: the earlier items (accounts
    // "<key_name>:<32 hex>") go, or every re-seal of a changed token would leave
    // one behind in the keychain for good. Done after the add, so a failure
    // here never loses the secret.
    NSDictionary* list = @{
        (__bridge ::id)kSecClass : (__bridge ::id)kSecClassGenericPassword,
        (__bridge ::id)kSecAttrService : service(),
        (__bridge ::id)kSecReturnAttributes : @YES,
        (__bridge ::id)kSecMatchLimit : (__bridge ::id)kSecMatchLimitAll,
    };
    CFTypeRef found = nullptr;
    if (SecItemCopyMatching((__bridge CFDictionaryRef)list, &found) == errSecSuccess && found)
    {
        NSArray*          items  = (__bridge_transfer NSArray*)found;
        const std::string prefix = key_name + ":";
        for (NSDictionary* item in items)
        {
            NSString* acct = item[(__bridge ::id)kSecAttrAccount];
            if (![acct isKindOfClass:[NSString class]])
                continue;
            const std::string a = acct.UTF8String ? acct.UTF8String : "";
            if (a.size() != prefix.size() + id.size() || a.compare(0, prefix.size(), prefix) != 0 ||
                a.compare(prefix.size(), std::string::npos, id) == 0 ||
                a.find_first_not_of("0123456789abcdef", prefix.size()) != std::string::npos)
                continue;
            NSDictionary* del = @{
                (__bridge ::id)kSecClass : (__bridge ::id)kSecClassGenericPassword,
                (__bridge ::id)kSecAttrService : service(),
                (__bridge ::id)kSecAttrAccount : acct,
            };
            SecItemDelete((__bridge CFDictionaryRef)del);
        }
    }
    return true;
}

bool macos_open(const std::string& key_name, const std::string& sealed, std::string& plain)
{
    if (sealed.compare(0, 4, "kc1:") != 0)
        return false;
    NSDictionary* q = @{
        (__bridge ::id)kSecClass : (__bridge ::id)kSecClassGenericPassword,
        (__bridge ::id)kSecAttrService : service(),
        (__bridge ::id)kSecAttrAccount : account(key_name, sealed.substr(4)),
        (__bridge ::id)kSecReturnData : @YES,
        (__bridge ::id)kSecMatchLimit : (__bridge ::id)kSecMatchLimitOne,
    };
    CFTypeRef out = nullptr;
    if (SecItemCopyMatching((__bridge CFDictionaryRef)q, &out) != errSecSuccess || !out)
        return false;
    NSData* d = (__bridge_transfer NSData*)out;
    plain.assign((const char*)d.bytes, d.length);
    return true;
}

} // namespace secret
} // namespace dil

//-----------------------------------------------------------------------------
// The menu bar (decision 10, M6): a declared MenuBar as native menus between Edit and Window
//-----------------------------------------------------------------------------

namespace dil {
namespace platform {
namespace macos {

namespace {

std::vector<void*> g_menu_ids;        // a native item's tag -> the DIL MenuItem it stands for
std::string        g_menu_signature;  // what was last built, to build again only when it changed
uint32_t           g_menu_version = 0xFFFFFFFFu;

void sign(const dil::menubar::Node& n, std::string& out)
{
    out += n.separator ? "-" : n.title;
    out += n.enabled ? '1' : '0';
    out += n.checkable ? (n.checked ? 'X' : 'O') : '.';
    out += '{';
    for (const dil::menubar::Node& c : n.children)
        sign(c, out);
    out += '}';
}

dil::desktop::mac::MenuItem convert(const dil::menubar::Node& n)
{
    dil::desktop::mac::MenuItem m;
    m.title     = n.title;
    m.separator = n.separator;
    m.enabled   = n.enabled;
    m.checkable = n.checkable;
    m.checked   = n.checked;
    m.id        = (int)g_menu_ids.size();
    g_menu_ids.push_back(n.self);
    for (const dil::menubar::Node& c : n.children)
        m.children.push_back(convert(c));
    return m;
}

} // namespace

void menu_item_chosen(int id)
{
    if (id >= 0 && id < (int)g_menu_ids.size() && g_menu_ids[(size_t)id])
        dil::menubar::trigger(g_menu_ids[(size_t)id]);
    menus_changed();
}

void menus_changed() { g_menu_version = 0xFFFFFFFFu; }

void sync_menus()
{
    std::vector<dil::menubar::Node> model;
    const bool have = dil::menubar::model(model);
    std::string sig;
    for (const dil::menubar::Node& n : model)
        sign(n, sig);
    if (sig == g_menu_signature && dil::menubar::version() == g_menu_version)
        return;
    g_menu_signature = sig;
    g_menu_version   = dil::menubar::version();
    g_menu_ids.clear();
    std::vector<dil::desktop::mac::MenuItem> menus;
    if (have)
        for (const dil::menubar::Node& n : model)
            menus.push_back(convert(n));
    dil::desktop::mac::set_app_menus(menus);
}

} // namespace macos
} // namespace platform
} // namespace dil
