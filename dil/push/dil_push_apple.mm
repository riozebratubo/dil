// dil::push on the Mac and iOS (D92 stage 4): APNs. The token is the system's
// (registerForRemoteNotifications), its callbacks added at run time to the class of
// the host's application delegate, so no host knows of push; a data push arrives at
// application:didReceiveRemoteNotification:. A push with a notification part is
// shown by the system, and its tap reaches dil::notify as a tap with source "push"
// (dil_notify_apple.mm), as on Android.
//
// APNs has no topics: subscribe() and unsubscribe() say so in the log, and the
// app's server sends to the token. The app needs the aps-environment entitlement,
// which comes with a provisioning profile of the developer's: without it the token
// never comes, and the log says why.
//
// rdil: rdil-push's apple.rs over rdil-sys's macos/apns.rs.

#include "dil/push/dil_push_backend.h"

#include "dil/runtime/dil_log.h"

#import <Foundation/Foundation.h>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#endif
#include <objc/runtime.h>

#include <string>

namespace dil {
namespace push {
namespace {

std::string hex(NSData* d)
{
    static const char* digits = "0123456789abcdef";
    std::string        out;
    const uint8_t*     p = (const uint8_t*)d.bytes;
    for (NSUInteger i = 0; i < d.length; ++i)
    {
        out += digits[p[i] >> 4];
        out += digits[p[i] & 15];
    }
    return out;
}

std::string text(id v)
{
    if (!v)
        return {};
    NSString* s = [v isKindOfClass:NSString.class] ? (NSString*)v : [v description];
    return std::string(s.UTF8String ?: "");
}

} // namespace

// A push's user info as a Message: aps.alert's title and body; every other key as data.
Message message_of(NSDictionary* info)
{
    Message m;
    id alert = info[@"aps"] ? info[@"aps"][@"alert"] : nil;
    if ([alert isKindOfClass:NSString.class])
        m.body = text(alert);
    else if ([alert isKindOfClass:NSDictionary.class])
    {
        m.title = text(alert[@"title"]);
        m.body  = text(alert[@"body"]);
    }
    for (id k in info)
        if (![k isEqual:@"aps"])
            m.data.emplace_back(text(k), text(info[k]));
    return m;
}

namespace {

void did_register(id, SEL, id, NSData* token) { deliver_token(hex(token)); }

void did_fail(id, SEL, id, NSError* err)
{
    ::dil::log_error("dil.push", "APNs gave no token: %s (the app needs the aps-environment entitlement, from a "
                                 "provisioning profile)",
                     err.localizedDescription.UTF8String ?: "");
}

#if TARGET_OS_IPHONE
void did_receive(id, SEL, id, NSDictionary* info, void (^done)(UIBackgroundFetchResult))
{
    deliver_message(message_of(info));
    if (done)
        done(UIBackgroundFetchResultNewData);
}
#else
void did_receive(id, SEL, id, NSDictionary* info) { deliver_message(message_of(info)); }
#endif

void add(Class cls, SEL sel, IMP imp, const char* types)
{
    if (!class_getInstanceMethod(cls, sel))
        class_addMethod(cls, sel, imp, types);
}

} // namespace

namespace backend {

bool available() { return true; }

void start()
{
    dispatch_async(dispatch_get_main_queue(), ^{
#if TARGET_OS_IPHONE
        UIApplication* app = UIApplication.sharedApplication;
#else
        NSApplication* app = NSApp;
#endif
        Class cls = app.delegate ? [app.delegate class] : nil;
        if (!cls)
        {
            ::dil::log_error("dil.push", "no application delegate to hear APNs on");
            return;
        }
        add(cls, @selector(application:didRegisterForRemoteNotificationsWithDeviceToken:), (IMP)&did_register, "v@:@@");
        add(cls, @selector(application:didFailToRegisterForRemoteNotificationsWithError:), (IMP)&did_fail, "v@:@@");
#if TARGET_OS_IPHONE
        add(cls, @selector(application:didReceiveRemoteNotification:fetchCompletionHandler:), (IMP)&did_receive, "v@:@@@?");
#else
        add(cls, @selector(application:didReceiveRemoteNotification:), (IMP)&did_receive, "v@:@@");
#endif
        [app registerForRemoteNotifications];
    });
}

void subscribe(const std::string& topic)
{
    ::dil::log_info("dil.push", "APNs has no topics (%s): the app's server sends to the token", topic.c_str());
}

void unsubscribe(const std::string&) {}

void delete_token()
{
    dispatch_async(dispatch_get_main_queue(), ^{
#if TARGET_OS_IPHONE
        [UIApplication.sharedApplication unregisterForRemoteNotifications];
#else
        [NSApp unregisterForRemoteNotifications];
#endif
    });
}

} // namespace backend
} // namespace push
} // namespace dil
