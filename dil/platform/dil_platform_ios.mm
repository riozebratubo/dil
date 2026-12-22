// dil::platform on the iPhone and iPad: see dil_platform_ios.h.

#include "dil/platform/dil_platform_ios.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_pick.h"
#include "dil/runtime/dil_screen.h"
#include "dil/support/ios/dil_view_uikit.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <Photos/Photos.h>
#import <PhotosUI/PhotosUI.h>
#import <Security/Security.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <UserNotifications/UserNotifications.h>

#include <atomic>
#include <string>
#include <vector>

namespace ios = dil::desktop::ios;

namespace dil {
namespace platform {
namespace ios {

namespace {

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
std::string utf8(NSString* s) { return s ? std::string(s.fileSystemRepresentation ?: "") : std::string(); }

// The view controller that is on top, where a sheet or picker is presented from.
UIViewController* top_controller()
{
    UIViewController* v = (__bridge UIViewController*)dil::desktop::ios::root_view_controller();
    while (v.presentedViewController)
        v = v.presentedViewController;
    return v;
}

// Where an iPad's popover points: the top middle of the view, where a toolbar's share button would be.
void anchor(UIPopoverPresentationController* p)
{
    if (!p)
        return;
    UIView* v = (__bridge UIView*)dil::desktop::ios::root_view();
    p.sourceView = v;
    p.sourceRect = CGRectMake(CGRectGetMidX(v.bounds) - 1, v.safeAreaInsets.top + 1, 2, 1);
    p.permittedArrowDirections = UIPopoverArrowDirectionUp | UIPopoverArrowDirectionDown;
}

// "*.zip", "*.tar.gz" -> the content types a picker filters by; empty when a filter allows everything.
NSArray<UTType*>* types_of(const std::vector<FileFilter>& filters, const std::vector<std::string>& mimes)
{
    NSMutableArray<UTType*>* out = [NSMutableArray array];
    for (const FileFilter& f : filters)
        for (const std::string& p : f.patterns)
        {
            if (p == "*" || p == "*.*")
                return @[ UTTypeItem ];
            const size_t dot = p.rfind('.');
            if (dot == std::string::npos)
                continue;
            if (UTType* t = [UTType typeWithFilenameExtension:ns(p.substr(dot + 1))])
                [out addObject:t];
        }
    for (const std::string& m : mimes)
    {
        if (m == "*/*")
            return @[ UTTypeItem ];
        if (UTType* t = [UTType typeWithMIMEType:ns(m)])
            [out addObject:t];
    }
    return out.count ? out : @[ UTTypeItem ];
}

//-----------------------------------------------------------------------------
// Pickers
//-----------------------------------------------------------------------------

} // namespace
} // namespace ios
} // namespace platform
} // namespace dil

// One object serves every picker; it is kept alive while one is up.
@interface DilPickerDelegate : NSObject <UIDocumentPickerDelegate, PHPickerViewControllerDelegate,
                                          UIImagePickerControllerDelegate, UINavigationControllerDelegate,
                                          UIAdaptivePresentationControllerDelegate>
{
@public
    std::function<void(const dil::platform::PickResult&)> done;
    std::string dest;      // an open: where the chosen file is copied ("" keeps it where the system put the copy)
    std::string photo_to;  // a photo: the file to write
    BOOL exporting;
}
@end

namespace {
DilPickerDelegate* g_picker = nil;   // the one in flight
std::atomic<bool>  g_busy{ false };

void finish(const dil::platform::PickResult& r)
{
    auto done = g_picker ? g_picker->done : nullptr;
    g_picker = nil;
    g_busy.store(false);
    dil::post([done, r]() {
        if (done)
            done(r);
    });
}

// An image upright (the camera's pixels carry an orientation flag DIL's decoder would ignore), as JPEG.
bool write_upright_jpeg(UIImage* img, const std::string& full)
{
    if (!img)
        return false;
    UIGraphicsImageRendererFormat* fmt = [UIGraphicsImageRendererFormat defaultFormat];
    fmt.scale = 1.0;
    fmt.opaque = YES;
    CGSize sz = img.size;
    const CGFloat longest = std::max(sz.width, sz.height);
    if (longest > 4096)
    {
        const CGFloat k = 4096 / longest;
        sz = CGSizeMake(floor(sz.width * k), floor(sz.height * k));
    }
    UIGraphicsImageRenderer* r = [[UIGraphicsImageRenderer alloc] initWithSize:sz format:fmt];
    UIImage* up = [r imageWithActions:^(UIGraphicsImageRendererContext* c) {
        (void)c;
        [img drawInRect:CGRectMake(0, 0, sz.width, sz.height)];
    }];
    NSData* d = UIImageJPEGRepresentation(up, 0.9);
    if (!d)
        return false;
    NSString* dir = [[NSString stringWithUTF8String:full.c_str()] stringByDeletingLastPathComponent];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    return [d writeToFile:[NSString stringWithUTF8String:full.c_str()] atomically:YES];
}

dil::platform::PickResult photo_result(bool ok, const std::string& full, const std::string& error)
{
    dil::platform::PickResult r;
    r.ok    = ok;
    r.path  = ok ? full : std::string();
    r.name  = ok ? full.substr(full.find_last_of('/') + 1) : std::string();
    r.error = ok ? std::string() : error;
    return r;
}
} // namespace

@implementation DilPickerDelegate

- (void)documentPicker:(UIDocumentPickerViewController*)c didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls
{
    (void)c;
    dil::platform::PickResult r;
    NSURL* u = urls.firstObject;
    if (u)
    {
        r.name = std::string(u.lastPathComponent.UTF8String ?: "");
        if (exporting)
        {
            r.ok   = true;
            r.path = std::string(u.path.fileSystemRepresentation ?: "");
        }
        else
        {
            // asCopy: the system already put a copy in the sandbox; it is moved to where the app asked.
            const BOOL scoped = [u startAccessingSecurityScopedResource];
            const std::string chosen = std::string(u.path.fileSystemRepresentation ?: "");
            if (dest.empty())
            {
                r.ok   = true;
                r.path = chosen;
            }
            else
            {
                NSString* to = [NSString stringWithUTF8String:dest.c_str()];
                [NSFileManager.defaultManager removeItemAtPath:to error:nil];
                [NSFileManager.defaultManager createDirectoryAtPath:to.stringByDeletingLastPathComponent
                                        withIntermediateDirectories:YES attributes:nil error:nil];
                NSError* err = nil;
                r.ok   = [NSFileManager.defaultManager copyItemAtURL:u toURL:[NSURL fileURLWithPath:to] error:&err];
                r.path = r.ok ? dest : std::string();
                if (!r.ok)
                    r.error = std::string(err.localizedDescription.UTF8String ?: "");
            }
            if (scoped)
                [u stopAccessingSecurityScopedResource];
        }
    }
    finish(r);
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)c
{
    (void)c;
    finish(dil::platform::PickResult());
}

- (void)picker:(PHPickerViewController*)p didFinishPicking:(NSArray<PHPickerResult*>*)results
{
    [p dismissViewControllerAnimated:YES completion:nil];
    PHPickerResult* first = results.firstObject;
    if (!first || ![first.itemProvider canLoadObjectOfClass:UIImage.class])
    {
        finish(dil::platform::PickResult());
        return;
    }
    const std::string full = photo_to;
    [first.itemProvider loadObjectOfClass:UIImage.class completionHandler:^(id<NSItemProviderReading> obj, NSError* err) {
        UIImage* img = [obj isKindOfClass:UIImage.class] ? (UIImage*)obj : nil;
        const bool ok = write_upright_jpeg(img, full);
        const std::string why = ok ? std::string() : std::string(err.localizedDescription.UTF8String ?: "the picture could not be read");
        dispatch_async(dispatch_get_main_queue(), ^{ finish(photo_result(ok, full, why)); });
    }];
}

- (void)imagePickerController:(UIImagePickerController*)p didFinishPickingMediaWithInfo:(NSDictionary<UIImagePickerControllerInfoKey, id>*)info
{
    UIImage* img = info[UIImagePickerControllerOriginalImage];
    const std::string full = photo_to;
    [p dismissViewControllerAnimated:YES completion:^{
        const bool ok = write_upright_jpeg(img, full);
        finish(photo_result(ok, full, ok ? "" : "the picture could not be written"));
    }];
}

- (void)imagePickerControllerDidCancel:(UIImagePickerController*)p
{
    [p dismissViewControllerAnimated:YES completion:^{ finish(dil::platform::PickResult()); }];
}

// A sheet swiped away is a cancel.
- (void)presentationControllerDidDismiss:(UIPresentationController*)pc
{
    (void)pc;
    if (g_picker == self)
        finish(dil::platform::PickResult());
}

@end

namespace dil {
namespace platform {
namespace ios {
namespace {

bool hook_open(const OpenRequest& q, PickDone done)
{
    if (g_busy.exchange(true))
        return false;
    // Copies: the block runs after this call has returned, and a C++ reference captured by a block is still a reference
    // to the caller's request, which is gone by then.
    const std::string dest = q.dest_path;
    const std::string title = q.title;
    const std::vector<FileFilter> filters = q.filters;
    const std::vector<std::string> mimes = q.mime_types;
    dispatch_async(dispatch_get_main_queue(), ^{
        UIDocumentPickerViewController* p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:types_of(filters, mimes)
                                                                                                         asCopy:YES];
        p.allowsMultipleSelection = NO;
        if (!title.empty())
            p.title = ns(title);
        g_picker = [[DilPickerDelegate alloc] init];
        g_picker->done = done;
        g_picker->dest = dest;
        g_picker->exporting = NO;
        p.delegate = g_picker;
        [top_controller() presentViewController:p animated:YES completion:nil];
    });
    return true;
}

bool hook_save(const SaveRequest& q, PickDone done)
{
    if (g_busy.exchange(true))
        return false;
    const std::string src = q.source_path, name = q.suggested_name;
    dispatch_async(dispatch_get_main_queue(), ^{
        // The picker exports a file: the source copied under the suggested name into a temporary folder first.
        NSString* tmp = [NSTemporaryDirectory() stringByAppendingPathComponent:@"export-dil"];
        [NSFileManager.defaultManager createDirectoryAtPath:tmp withIntermediateDirectories:YES attributes:nil error:nil];
        NSString* leaf = name.empty() ? ns(src).lastPathComponent : ns(name);
        NSString* file = [tmp stringByAppendingPathComponent:leaf];
        [NSFileManager.defaultManager removeItemAtPath:file error:nil];
        NSError* err = nil;
        if (!src.empty() && ![NSFileManager.defaultManager copyItemAtPath:ns(src) toPath:file error:&err])
        {
            PickResult r;
            r.error = std::string(err.localizedDescription.UTF8String ?: "the file could not be copied");
            g_picker = [[DilPickerDelegate alloc] init];
            g_picker->done = done;
            finish(r);
            return;
        }
        if (src.empty())
            [@"" writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil];
        UIDocumentPickerViewController* p = [[UIDocumentPickerViewController alloc] initForExportingURLs:@[ [NSURL fileURLWithPath:file] ] asCopy:YES];
        g_picker = [[DilPickerDelegate alloc] init];
        g_picker->done = done;
        g_picker->exporting = YES;
        p.delegate = g_picker;
        [top_controller() presentViewController:p animated:YES completion:nil];
    });
    return true;
}

//-----------------------------------------------------------------------------
// Share
//-----------------------------------------------------------------------------

bool hook_share(const std::string& path, const std::string& mime, const std::string& title)
{
    (void)mime;
    (void)title;
    NSURL* url = [NSURL fileURLWithPath:ns(path)];
    dispatch_async(dispatch_get_main_queue(), ^{
        UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[ url ] applicationActivities:nil];
        anchor(a.popoverPresentationController);
        [top_controller() presentViewController:a animated:YES completion:nil];
    });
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
// The camera and the photo picker
//-----------------------------------------------------------------------------

bool hook_photo(const std::string& path_under_files_dir, PickDone done)
{
    if (path_under_files_dir.empty() || path_under_files_dir.find("..") != std::string::npos)
        return false;
    if (g_busy.exchange(true))
        return false;
    const std::string full = files_dir() + "/" + path_under_files_dir;
    dispatch_async(dispatch_get_main_queue(), ^{
        g_picker = [[DilPickerDelegate alloc] init];
        g_picker->done = done;
        g_picker->photo_to = full;
        const BOOL have_camera = [UIImagePickerController isSourceTypeAvailable:UIImagePickerControllerSourceTypeCamera];
        // Without its usage string TCC kills the app on first use of the camera: say so, and use the photo picker.
        const BOOL usage = [NSBundle.mainBundle objectForInfoDictionaryKey:@"NSCameraUsageDescription"] != nil;
        if (have_camera && !usage)
            dil::log_error("dil", "the camera needs a usage string: IosManifest.json \"usage\": { \"camera\": \"...\" }; the photo picker is used");
        if (have_camera && usage)
        {
            UIImagePickerController* p = [[UIImagePickerController alloc] init];
            p.sourceType = UIImagePickerControllerSourceTypeCamera;
            p.delegate = g_picker;
            p.presentationController.delegate = g_picker;
            [top_controller() presentViewController:p animated:YES completion:nil];
            return;
        }
        // No camera (the simulator) or no way to ask for it: pick a photo, which needs no permission.
        PHPickerConfiguration* cfg = [[PHPickerConfiguration alloc] init];
        cfg.filter = [PHPickerFilter imagesFilter];
        cfg.selectionLimit = 1;
        PHPickerViewController* p = [[PHPickerViewController alloc] initWithConfiguration:cfg];
        p.delegate = g_picker;
        p.presentationController.delegate = g_picker;
        [top_controller() presentViewController:p animated:YES completion:nil];
    });
    return true;
}

//-----------------------------------------------------------------------------
// Permissions: TCC
//-----------------------------------------------------------------------------

enum class Tcc { None, Camera, Microphone, Photos, Bluetooth, Notifications };

Tcc tcc_of(const std::string& name)
{
    if (name == "android.permission.CAMERA")
        return Tcc::Camera;
    if (name == "android.permission.RECORD_AUDIO")
        return Tcc::Microphone;
    if (name == "android.permission.READ_MEDIA_IMAGES" || name == "android.permission.READ_EXTERNAL_STORAGE")
        return Tcc::Photos;
    if (name.find("BLUETOOTH") != std::string::npos)
        return Tcc::Bluetooth;
    if (name == "android.permission.POST_NOTIFICATIONS")
        return Tcc::Notifications;
    return Tcc::None;
}

std::atomic<int> g_notify_status{ -1 };   // UNAuthorizationStatus, read on a queue of its own

bool hook_has(const char* name)
{
    switch (tcc_of(name ? name : ""))
    {
    case Tcc::Camera:
        return [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo] == AVAuthorizationStatusAuthorized;
    case Tcc::Microphone:
        return [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] == AVAuthorizationStatusAuthorized;
    case Tcc::Photos:
        return [PHPhotoLibrary authorizationStatusForAccessLevel:PHAccessLevelReadWrite] == PHAuthorizationStatusAuthorized;
    case Tcc::Bluetooth:
        return CBManager.authorization == CBManagerAuthorizationAllowedAlways;
    case Tcc::Notifications:
    {
        [UNUserNotificationCenter.currentNotificationCenter getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* s) {
            const int was = g_notify_status.exchange((int)s.authorizationStatus);
            if (was != (int)s.authorizationStatus)
                dil::post([] { permissions_changed(); });
        }];
        const int st = g_notify_status.load();
        return st == UNAuthorizationStatusAuthorized || st == UNAuthorizationStatusProvisional;
    }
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
        const Tcc t = tcc_of(names[i]);
        switch (t)
        {
        case Tcc::Camera:
        case Tcc::Microphone:
        {
            NSString* key = t == Tcc::Camera ? @"NSCameraUsageDescription" : @"NSMicrophoneUsageDescription";
            if (![NSBundle.mainBundle objectForInfoDictionaryKey:key])
            {
                dil::log_error("dil", "%s needs its usage string in IosManifest.json \"usage\"", names[i].c_str());
                break;
            }
            [AVCaptureDevice requestAccessForMediaType:t == Tcc::Camera ? AVMediaTypeVideo : AVMediaTypeAudio
                                     completionHandler:^(BOOL) { dil::post([] { permissions_changed(); }); }];
            break;
        }
        case Tcc::Photos:
            if (![NSBundle.mainBundle objectForInfoDictionaryKey:@"NSPhotoLibraryUsageDescription"])
            {
                dil::log_error("dil", "%s needs its usage string in IosManifest.json \"usage\": { \"photos\": ... }", names[i].c_str());
                break;
            }
            [PHPhotoLibrary requestAuthorizationForAccessLevel:PHAccessLevelReadWrite handler:^(PHAuthorizationStatus) {
                dil::post([] { permissions_changed(); });
            }];
            break;
        case Tcc::Bluetooth:
            if (![NSBundle.mainBundle objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"])
            {
                dil::log_error("dil", "Bluetooth needs its usage string in IosManifest.json \"usage\"");
                break;
            }
            dispatch_async(dispatch_get_main_queue(), ^{
                if (!g_bt_prompt && CBManager.authorization == CBManagerAuthorizationNotDetermined)
                    g_bt_prompt = [[CBCentralManager alloc] initWithDelegate:nil queue:nil
                                                                     options:@{ CBCentralManagerOptionShowPowerAlertKey : @NO }];
            });
            // The answer comes when the app is active again (the host bumps the version on every return).
            dil::after(1500, [] { permissions_changed(); });
            break;
        case Tcc::Notifications:
            [UNUserNotificationCenter.currentNotificationCenter
                requestAuthorizationWithOptions:UNAuthorizationOptionAlert | UNAuthorizationOptionSound | UNAuthorizationOptionBadge
                              completionHandler:^(BOOL granted, NSError*) {
                                  g_notify_status.store(granted ? UNAuthorizationStatusAuthorized : UNAuthorizationStatusDenied);
                                  dil::post([] { permissions_changed(); });
                              }];
            break;
        case Tcc::None:
            break;
        }
    }
    dil::post([] { permissions_changed(); });
}

} // namespace

void install()
{
    set_pick_hooks(&hook_open, &hook_save, &hook_photo);
    set_share_hook(&hook_share);
    set_standard_locations_hook(&hook_locations);
    set_permission_hooks(&hook_has, &hook_request);
    set_vibrate_hook(+[](int ms) { dil::desktop::ios::haptic(ms); });
}

} // namespace ios
} // namespace platform

//-----------------------------------------------------------------------------
// dil::secret on the Keychain
//-----------------------------------------------------------------------------
//
// The secret is a generic password in the app's keychain under {service: the bundle id, account:
// "<key_name>:<random id>"}; the blob handed back is "kc1:<id>", useless without the keychain -- the shape of the
// Linux Secret Service store and the Mac's. Q13: available after the first unlock and never restored to another
// device (kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly), so a background refresh can read it.

namespace secret {

namespace {

NSString* service() { return [NSString stringWithUTF8String:platform::app_id().c_str()] ?: @"dil"; }

NSString* account(const std::string& key_name, const std::string& id)
{
    return [NSString stringWithUTF8String:(key_name + ":" + id).c_str()] ?: @"";
}

} // namespace

bool ios_available() { return true; }

bool ios_seal(const std::string& key_name, const std::string& plain, std::string& sealed)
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
        (__bridge ::id)kSecAttrAccessible : (__bridge ::id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly,
    };
    if (SecItemAdd((__bridge CFDictionaryRef)add, nullptr) != errSecSuccess)
        return false;
    sealed = "kc1:" + id;

    // A seal replaces what this key_name held, as on the Mac and Linux: the earlier items (accounts
    // "<key_name>:<32 hex>") go, or every re-seal of a changed token left one behind in the keychain for good
    // (review 2026-11-06b). Done after the add, so a failure here never loses the secret.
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

bool ios_open(const std::string& key_name, const std::string& sealed, std::string& plain)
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
