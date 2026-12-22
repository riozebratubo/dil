// inbound_host_start() on iOS -- see dil_inbound.h -- and what the share
// extension (dil/platform/ios/DilShareExtension.mm) leaves for the app: each
// share a directory under the app group's dil_shared/, its files beside a
// share.txt manifest. Drained when the app starts, when the extension opens it
// (<bundle id>-dilshare://share) and each time it comes to the front.
//
// The group and the scheme follow from the bundle id, as dil_inbound.cmake
// writes them: group.<bundle id>, <bundle id, lower case>-dilshare.

#include "dil/platform/dil_inbound.h"
#include "dil/runtime/dil_log.h"

#import <Foundation/Foundation.h>

#include <string>
#include <vector>

namespace dil {
namespace platform {
namespace {

std::string utf8(NSString* s) { return s ? std::string(s.UTF8String ?: "") : std::string(); }

std::string share_scheme()
{
    return utf8(NSBundle.mainBundle.bundleIdentifier.lowercaseString) + "-dilshare";
}

std::string unescape(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '\\' && i + 1 < s.size())
        {
            const char c = s[++i];
            out += c == 't' ? '\t' : c == 'n' ? '\n' : c == 'r' ? '\r' : c;
        }
        else
            out += s[i];
    }
    return out;
}

void drain()
{
    NSString* group = [@"group." stringByAppendingString:NSBundle.mainBundle.bundleIdentifier ?: @""];
    NSURL* container = [NSFileManager.defaultManager containerURLForSecurityApplicationGroupIdentifier:group];
    if (!container)
        return;
    NSURL* root = [container URLByAppendingPathComponent:@"dil_shared"];
    NSArray<NSString*>* names = [[NSFileManager.defaultManager contentsOfDirectoryAtPath:root.path error:nil]
        sortedArrayUsingSelector:@selector(compare:)];
    const NSTimeInterval now = NSDate.date.timeIntervalSince1970;
    for (NSString* name in names)
    {
        NSURL* dir      = [root URLByAppendingPathComponent:name];
        NSURL* manifest = [dir URLByAppendingPathComponent:@"share.txt"];
        NSString* body  = [NSString stringWithContentsOfURL:manifest encoding:NSUTF8StringEncoding error:nil];
        if (!body)
        {
            // Taken before (the files are the app's now) or never finished: a week, then gone.
            if (now - name.doubleValue / 1000.0 > 7 * 24 * 3600)
                [NSFileManager.defaultManager removeItemAtURL:dir error:nil];
            continue;
        }
        [NSFileManager.defaultManager removeItemAtURL:manifest error:nil];
        Shared s;
        for (NSString* line in [body componentsSeparatedByString:@"\n"])
        {
            NSArray<NSString*>* f = [line componentsSeparatedByString:@"\t"];
            if (f.count >= 2 && [f[0] isEqualToString:@"text"])
                s.text = unescape(utf8(f[1]));
            else if (f.count >= 2 && [f[0] isEqualToString:@"subject"])
                s.subject = unescape(utf8(f[1]));
            else if (f.count >= 3 && [f[0] isEqualToString:@"file"])
            {
                s.files.push_back(utf8([dir URLByAppendingPathComponent:f[1]].path));
                s.mime_types.push_back(utf8(f[2]));
            }
        }
        deliver_shared(s);
    }
}

} // namespace

void inbound_host_start()
{
    install_links();
    drain();
}

bool inbound_open_url(const std::string& url)
{
    const std::string scheme = share_scheme() + ":";
    if (url.compare(0, scheme.size(), scheme) != 0)
        return false;
    // Text with no app group to carry it: in the link itself.
    NSURLComponents* c = [NSURLComponents componentsWithString:[NSString stringWithUTF8String:url.c_str()]];
    Shared s;
    for (NSURLQueryItem* q in c.queryItems)
        if ([q.name isEqualToString:@"text"])
            s.text = utf8(q.value);
        else if ([q.name isEqualToString:@"subject"])
            s.subject = utf8(q.value);
    if (!s.text.empty())
        deliver_shared(s);
    drain();
    return true;
}

void inbound_resume() { drain(); }

} // namespace platform
} // namespace dil
