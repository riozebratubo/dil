// dil::notify on iOS, iPadOS and macOS (the Mac from rdil's D91): local
// notifications through UNUserNotificationCenter. On the Mac only an app in a bundle has a centre (a bare
// executable, a test's, would throw at the first call): there available() is false and the front's fallback
// (the log and a drawn toast) answers.
//
// A notification is a request with a content and, when it is scheduled, a trigger; it carries its payload in its
// user info, so the tap that launches the app (or brings it forward) hands it back even if the process was killed
// in between. There are no channels on iOS: create_channel() is a no-op, importance is the person's setting, and
// `ongoing` and `progress` have no counterpart (a notification cannot be pinned or hold a bar). A schedule repeats
// only when its interval is the repeat (iOS repeats a time-interval trigger at its own interval, no less than a
// minute); one with a first time of its own fires once.
#include "dil/notify/dil_notify_backend.h"
#include "dil/notify/dil_notify_apple.h"

#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_app_window.h"

#import <UserNotifications/UserNotifications.h>
#include <TargetConditionals.h>

#include <atomic>
#include <map>
#include <math.h>

@interface DilNotifyDelegate : NSObject <UNUserNotificationCenterDelegate>
@end

namespace {
std::atomic<int> g_next_id{ 1000 };
std::atomic<int> g_status{ -1 };   // UNAuthorizationStatus, once read
DilNotifyDelegate* g_delegate = nil;

NSString* ident(int id) { return [NSString stringWithFormat:@"dil.%d", id]; }
NSString* alarm_ident(int id) { return [NSString stringWithFormat:@"dil.alarm.%d", id]; }

void (*g_act_hook)(int, const std::string&, const std::string&) = nullptr;
// The alarms' categories, by alarm id (each its own buttons): what
// setNotificationCategories is given whole each time one changes. Main thread.
std::map<int, UNNotificationCategory*> g_categories;

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

void refresh_status()
{
    [UNUserNotificationCenter.currentNotificationCenter getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* s) {
        g_status.store((int)s.authorizationStatus);
    }];
}

bool allowed()
{
    const int s = g_status.load();
#if TARGET_OS_IPHONE
    return s == UNAuthorizationStatusAuthorized || s == UNAuthorizationStatusProvisional || s == UNAuthorizationStatusEphemeral;
#else
    // Ephemeral (an App Clip's) is iOS's alone
    return s == UNAuthorizationStatusAuthorized || s == UNAuthorizationStatusProvisional;
#endif
}

// show() and schedule() post while the settings answer is still out (-1): the
// centre itself drops an unauthorized request, so a notification fired right
// at launch is not lost to the asynchronous first fetch. permitted() stays
// strict: it is what an app checks before asking for the permission.
bool may_post()
{
    return g_status.load() < 0 || allowed();
}

UNMutableNotificationContent* content_of(const dil::notify::Notification& n)
{
    UNMutableNotificationContent* c = [[UNMutableNotificationContent alloc] init];
    c.title = [NSString stringWithUTF8String:n.title.c_str()] ?: @"";
    c.body  = [NSString stringWithUTF8String:n.body.c_str()] ?: @"";
    if (!n.silent)
        c.sound = UNNotificationSound.defaultSound;
    c.userInfo = @{ @"dil.payload" : [NSString stringWithUTF8String:n.payload.c_str()] ?: @"", @"dil.id" : @(n.id) };
    return c;
}
} // namespace

@implementation DilNotifyDelegate

// On screen the banner still shows (the Android shade's counterpart).
- (void)userNotificationCenter:(UNUserNotificationCenter*)c willPresentNotification:(UNNotification*)n
         withCompletionHandler:(void (^)(UNNotificationPresentationOptions))done
{
    (void)c; (void)n;
    done(UNNotificationPresentationOptionBanner | UNNotificationPresentationOptionList | UNNotificationPresentationOptionSound);
}

- (void)userNotificationCenter:(UNUserNotificationCenter*)c didReceiveNotificationResponse:(UNNotificationResponse*)r
         withCompletionHandler:(void (^)(void))done
{
    (void)c;
    NSDictionary*     u       = r.notification.request.content.userInfo;
    const bool        alarm   = [u[@"dil.kind"] isEqual:@"alarm"];
    NSString*         action  = r.actionIdentifier ?: @"";
    const int         id      = [u[@"dil.id"] intValue];
    const std::string payload = std::string([u[@"dil.payload"] UTF8String] ?: "");
    if (alarm && [action isEqualToString:UNNotificationDismissActionIdentifier])
    {
        // swiped away: nothing to hand on
    }
    else if (alarm && ![action isEqualToString:UNNotificationDefaultActionIdentifier])
    {
        // a button of dil::alarm's notification (D92 stage 4)
        const std::string a = std::string(action.UTF8String ?: "");
        dil::post([id, a, payload]() {
            if (g_act_hook)
                g_act_hook(id, a, payload);
        });
    }
    else
    {
        // A tap shows the window: a launch for an alarm keeps it hidden until one.
        dil::post([]() { dil::app_window::show(); });
        dil::notify::Tap tap;
        tap.id      = id;
        tap.payload = payload;
        tap.source  = "local";
        if (u[@"aps"])
        {
            // A push's notification, shown by the system (D92 stage 4): as on Android, a tap with
            // source "push", its payload the data's "dil_payload", or all of the data as key=value lines.
            tap.id     = 0;
            tap.source = "push";
            if ([u[@"dil_payload"] isKindOfClass:NSString.class])
                tap.payload = std::string([u[@"dil_payload"] UTF8String] ?: "");
            else
            {
                tap.payload.clear();
                // NSString*, not `id`: the local `id` (the notification's) hides the type here.
                for (NSString* k in u)
                    if ([k isKindOfClass:NSString.class] && ![k isEqual:@"aps"] && [u[k] isKindOfClass:NSString.class])
                        tap.payload += std::string([k UTF8String]) + "=" + std::string([u[k] UTF8String]) + "\n";
            }
        }
        dil::notify::deliver_tap(tap);
    }
    done();
}

@end

namespace dil {
namespace notify {
namespace apple {

namespace {
void add_alarm(int id, int64_t at_unix_ms, bool sound, const std::string& title, const std::string& body,
               const std::string& payload, const std::vector<std::pair<std::string, std::string>>& actions);
}

void post_alarm(int id, const std::string& title, const std::string& body, const std::string& payload,
                const std::vector<std::pair<std::string, std::string>>& actions)
{
    add_alarm(id, 0, false, title, body, payload, actions);
}

void schedule_alarm(int id, int64_t at_unix_ms, const std::string& title, const std::string& body,
                    const std::string& payload, const std::vector<std::pair<std::string, std::string>>& actions)
{
    add_alarm(id, at_unix_ms, true, title, body, payload, actions);
}

namespace {
void add_alarm(int id, int64_t at_unix_ms, bool sound, const std::string& title, const std::string& body,
               const std::string& payload, const std::vector<std::pair<std::string, std::string>>& actions)
{
    if (!backend::available())
        return;
    backend::start_taps();
    NSMutableArray* buttons = [NSMutableArray array];
    for (size_t i = 0; i < actions.size() && i < 4; ++i)
        [buttons addObject:[UNNotificationAction actionWithIdentifier:ns(actions[i].first) title:ns(actions[i].second)
                                                              options:UNNotificationActionOptionNone]];
    NSString* cat_id = alarm_ident(id);
    g_categories[id] = [UNNotificationCategory categoryWithIdentifier:cat_id actions:buttons intentIdentifiers:@[]
                                                              options:UNNotificationCategoryOptionNone];
    NSMutableSet* all = [NSMutableSet set];
    for (auto& c : g_categories)
        [all addObject:c.second];
    UNUserNotificationCenter* center = UNUserNotificationCenter.currentNotificationCenter;
    [center setNotificationCategories:all];
    UNMutableNotificationContent* c = [[UNMutableNotificationContent alloc] init];
    c.title              = title.empty() ? @"Alarm" : ns(title);
    c.body               = ns(body);
    c.categoryIdentifier = cat_id;
    if (@available(macOS 12.0, iOS 15.0, *))
        c.interruptionLevel = UNNotificationInterruptionLevelTimeSensitive;
    c.userInfo = @{ @"dil.payload" : ns(payload), @"dil.id" : @(id), @"dil.kind" : @"alarm" };
    // silent where the app's task rings; no trigger: now
    if (sound)
        c.sound = UNNotificationSound.defaultSound;
    UNNotificationTrigger* when = nil;
    if (at_unix_ms > 0)
    {
        const double in = (double)at_unix_ms / 1000.0 - [NSDate date].timeIntervalSince1970;
        when            = [UNTimeIntervalNotificationTrigger triggerWithTimeInterval:(in < 1.0 ? 1.0 : in) repeats:NO];
    }
    [center addNotificationRequest:[UNNotificationRequest requestWithIdentifier:cat_id content:c trigger:when]
             withCompletionHandler:nil];
}
} // namespace

void remove_alarm(int id)
{
    if (!backend::available())
        return;
    UNUserNotificationCenter* c = UNUserNotificationCenter.currentNotificationCenter;
    [c removePendingNotificationRequestsWithIdentifiers:@[ alarm_ident(id) ]];
    [c removeDeliveredNotificationsWithIdentifiers:@[ alarm_ident(id) ]];
    g_categories.erase(id);
}

void set_act_hook(void (*hook)(int id, const std::string& action, const std::string& payload)) { g_act_hook = hook; }

} // namespace apple

namespace backend {

bool available()
{
#if TARGET_OS_IPHONE
    return true;
#else
    static const bool bundled = NSBundle.mainBundle.bundleIdentifier.length > 0;
    return bundled;
#endif
}

void create_channel(const Channel&) {}

int show(const Notification& n)
{
    if (!g_delegate)
        start_taps();
    if (!may_post())
        return 0;
    Notification m = n;
    if (m.id == 0)
        m.id = g_next_id.fetch_add(1);
    UNNotificationRequest* r = [UNNotificationRequest requestWithIdentifier:ident(m.id) content:content_of(m)
                                                                    trigger:[UNTimeIntervalNotificationTrigger triggerWithTimeInterval:0.5 repeats:NO]];
    [UNUserNotificationCenter.currentNotificationCenter addNotificationRequest:r withCompletionHandler:nil];
    return m.id;
}

int schedule(const Notification& n, int64_t at_unix_ms, int64_t repeat_ms)
{
    if (!g_delegate)
        start_taps();
    if (!may_post())
        return 0;
    Notification m = n;
    if (m.id == 0)
        m.id = g_next_id.fetch_add(1);
    const double now = [NSDate date].timeIntervalSince1970 * 1000.0;
    double in = ((double)at_unix_ms - now) / 1000.0;
    if (in < 1.0)
        in = 1.0;
    bool repeats = false;
    if (repeat_ms >= 60000 && fabs(in - repeat_ms / 1000.0) < 1.5)
    {
        repeats = true;
        in = repeat_ms / 1000.0;
    }
    UNNotificationRequest* r = [UNNotificationRequest requestWithIdentifier:ident(m.id) content:content_of(m)
                                                                    trigger:[UNTimeIntervalNotificationTrigger triggerWithTimeInterval:in repeats:repeats]];
    [UNUserNotificationCenter.currentNotificationCenter addNotificationRequest:r withCompletionHandler:nil];
    return m.id;
}

void cancel(int id)
{
    UNUserNotificationCenter* c = UNUserNotificationCenter.currentNotificationCenter;
    [c removePendingNotificationRequestsWithIdentifiers:@[ ident(id) ]];
    [c removeDeliveredNotificationsWithIdentifiers:@[ ident(id) ]];
}

void cancel_all()
{
    UNUserNotificationCenter* c = UNUserNotificationCenter.currentNotificationCenter;
    [c removeAllPendingNotificationRequests];
    [c removeAllDeliveredNotifications];
}

bool permitted()
{
    refresh_status();
    return allowed();
}

void request_permission(std::function<void(bool)> done)
{
    [UNUserNotificationCenter.currentNotificationCenter
        requestAuthorizationWithOptions:UNAuthorizationOptionAlert | UNAuthorizationOptionSound | UNAuthorizationOptionBadge
                      completionHandler:^(BOOL granted, NSError*) {
                          g_status.store(granted ? UNAuthorizationStatusAuthorized : UNAuthorizationStatusDenied);
                          dil::post([done, granted]() {
                              if (done)
                                  done(granted);
                          });
                      }];
}

bool can_schedule_exact() { return true; }
void open_exact_alarm_settings() {}

// The delegate must be in place before the app finishes launching for the tap that launched it to arrive:
// dil_main() runs first, so the first set_tap_hook() is early enough.
void start_taps()
{
    if (g_delegate || !available())
        return;
    g_delegate = [[DilNotifyDelegate alloc] init];
    UNUserNotificationCenter.currentNotificationCenter.delegate = g_delegate;
    refresh_status();
}

} // namespace backend
} // namespace notify
} // namespace dil
