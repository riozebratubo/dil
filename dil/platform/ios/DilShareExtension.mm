// The iOS share extension dil_app(... SHARE_IN ...) builds: a
// second binary, <App>.app/PlugIns/Share.appex, with no UI of its own.
// Objective-C++ only because the iOS build enables OBJCXX and not OBJC.
//
// It takes what the share sheet hands it -- text, web links, images, files --
// copies the files into the app group's container (group.<bundle id>), writes
// a manifest beside them, and opens the app through its reserved scheme
// (<bundle id>-dilshare:). The app (dil/platform/dil_inbound_ios.mm) drains
// the container when that link arrives and each time it comes to the front,
// so a share is not lost when the system will not open the app.
//
// Without an app group (a free Personal Team cannot have one) text and links
// still travel, in the link's query; files do not.
//
// The extension's Info.plist names the group and the scheme:
//   DilAppGroup   group.<bundle id>
//   DilAppScheme  <bundle id>-dilshare

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

@interface DilShareViewController : UIViewController
@end

@implementation DilShareViewController
{
    BOOL _started;
}

static NSString* DilEscape(NSString* s)
{
    // One manifest line per field: tabs and newlines escaped.
    s = [s stringByReplacingOccurrencesOfString:@"\\" withString:@"\\\\"];
    s = [s stringByReplacingOccurrencesOfString:@"\t" withString:@"\\t"];
    s = [s stringByReplacingOccurrencesOfString:@"\n" withString:@"\\n"];
    return [s stringByReplacingOccurrencesOfString:@"\r" withString:@"\\r"];
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if (_started)
        return;
    _started = YES;

    NSString* group  = [NSBundle.mainBundle objectForInfoDictionaryKey:@"DilAppGroup"];
    NSString* scheme = [NSBundle.mainBundle objectForInfoDictionaryKey:@"DilAppScheme"];
    NSURL* container = group ? [NSFileManager.defaultManager containerURLForSecurityApplicationGroupIdentifier:group] : nil;
    NSString* stamp  = [NSString stringWithFormat:@"%lld", (long long)(NSDate.date.timeIntervalSince1970 * 1000.0)];
    NSURL* dir = container ? [[container URLByAppendingPathComponent:@"dil_shared"] URLByAppendingPathComponent:stamp]
                           : nil;
    if (dir)
        [NSFileManager.defaultManager createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil];

    NSMutableArray<NSString*>* texts = [NSMutableArray array];
    NSMutableArray<NSString*>* files = [NSMutableArray array];   // "name\tmime"
    __block NSString* subject = @"";
    dispatch_group_t wait = dispatch_group_create();
    NSObject* lock = [NSObject new];

    for (NSExtensionItem* item in self.extensionContext.inputItems)
    {
        if (item.attributedTitle.string.length)
            subject = item.attributedTitle.string;
        for (NSItemProvider* p in item.attachments)
        {
            UTType* file = nil;
            for (NSString* t in p.registeredTypeIdentifiers)
            {
                UTType* u = [UTType typeWithIdentifier:t];
                if (u && ([u conformsToType:UTTypeImage] || [u conformsToType:UTTypeMovie] ||
                          [u conformsToType:UTTypeAudio] || [u conformsToType:UTTypePDF] ||
                          ([u conformsToType:UTTypeData] && ![u conformsToType:UTTypeText] &&
                           ![u conformsToType:UTTypeURL])))
                {
                    file = u;
                    break;
                }
            }
            if (file && dir)
            {
                dispatch_group_enter(wait);
                [p loadFileRepresentationForTypeIdentifier:file.identifier
                                         completionHandler:^(NSURL* url, NSError* err) {
                    (void)err;
                    if (url)
                    {
                        NSString* name = url.lastPathComponent.length ? url.lastPathComponent : @"shared";
                        NSURL* to = [dir URLByAppendingPathComponent:name];
                        // The free name and the copy into it under one lock: two attachments of the same
                        // name ("image.jpeg" twice) both found it free, and the second copy failed -- that
                        // file was lost (review 2026-11-06b).
                        @synchronized (lock)
                        {
                            for (int n = 2; [NSFileManager.defaultManager fileExistsAtPath:to.path]; ++n)
                                to = [dir URLByAppendingPathComponent:[NSString stringWithFormat:@"%d_%@", n, name]];
                            if ([NSFileManager.defaultManager copyItemAtURL:url toURL:to error:nil])
                            {
                                NSString* mime = file.preferredMIMEType ?: @"application/octet-stream";
                                [files addObject:[NSString stringWithFormat:@"%@\t%@", to.lastPathComponent, mime]];
                            }
                        }
                    }
                    dispatch_group_leave(wait);
                }];
            }
            else if ([p hasItemConformingToTypeIdentifier:UTTypeURL.identifier])
            {
                dispatch_group_enter(wait);
                [p loadItemForTypeIdentifier:UTTypeURL.identifier options:nil
                           completionHandler:^(id<NSSecureCoding> v, NSError* err) {
                    (void)err;
                    NSURL* u = [(NSObject*)v isKindOfClass:NSURL.class] ? (NSURL*)v : nil;
                    if (u && !u.isFileURL)
                        @synchronized (lock) { [texts addObject:u.absoluteString]; }
                    dispatch_group_leave(wait);
                }];
            }
            else if ([p hasItemConformingToTypeIdentifier:UTTypePlainText.identifier])
            {
                dispatch_group_enter(wait);
                [p loadItemForTypeIdentifier:UTTypePlainText.identifier options:nil
                           completionHandler:^(id<NSSecureCoding> v, NSError* err) {
                    (void)err;
                    NSString* s = [(NSObject*)v isKindOfClass:NSString.class] ? (NSString*)v : nil;
                    if (s.length)
                        @synchronized (lock) { [texts addObject:s]; }
                    dispatch_group_leave(wait);
                }];
            }
        }
    }

    dispatch_group_notify(wait, dispatch_get_main_queue(), ^{
        NSString* text = [texts componentsJoinedByString:@"\n"];
        NSURLComponents* link = [NSURLComponents new];
        link.scheme = scheme;
        link.host   = @"share";
        if (dir)
        {
            // The manifest last: the app takes a directory only once it is there.
            NSMutableString* m = [NSMutableString string];
            [m appendFormat:@"text\t%@\nsubject\t%@\n", DilEscape(text), DilEscape(subject)];
            for (NSString* f in files)
                [m appendFormat:@"file\t%@\n", f];
            [m writeToURL:[dir URLByAppendingPathComponent:@"share.txt"] atomically:YES
                 encoding:NSUTF8StringEncoding error:nil];
        }
        else
            link.queryItems = @[ [NSURLQueryItem queryItemWithName:@"text" value:text],
                                 [NSURLQueryItem queryItemWithName:@"subject" value:subject] ];
        [self openApp:link.URL];
        [self.extensionContext completeRequestReturningItems:@[] completionHandler:nil];
    });
}

// An extension has no UIApplication of its own to ask; the responder chain
// reaches the host app's, which opens the containing app by its scheme.
- (void)openApp:(NSURL*)url
{
    if (!url)
        return;
    for (UIResponder* r = self; r; r = r.nextResponder)
        if ([r isKindOfClass:UIApplication.class])
        {
            [(UIApplication*)r openURL:url options:@{} completionHandler:nil];
            return;
        }
}

@end
