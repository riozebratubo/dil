// ax-smoke: launches a built DIL .app, walks its accessibility tree with AXUIElement -- what
// VoiceOver and Accessibility Inspector read -- prints it, presses the first button whose title contains a string,
// and checks the tree reads differently afterwards (the press reached the app as a click).
//
//   tools/macos/ax-smoke/build.sh
//   build/ax-smoke out/blank-macos/Blank.app "Tap me"
//
// The terminal running it needs System Settings > Privacy & Security > Accessibility (once). Exit code 0 when the
// tree has nodes, the button was found and pressed, and the tree changed; 1 otherwise; 2 without the permission.
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>

static NSString* attr(AXUIElementRef e, CFStringRef name)
{
    CFTypeRef v = NULL;
    if (AXUIElementCopyAttributeValue(e, name, &v) != kAXErrorSuccess || !v)
        return nil;
    NSString* s = [(__bridge id)v isKindOfClass:[NSString class]] ? (__bridge NSString*)v : [(__bridge id)v description];
    s = [s copy];
    CFRelease(v);
    return s;
}

static void walk(AXUIElementRef e, int depth, NSMutableString* out, AXUIElementRef* found, NSString* want)
{
    NSString* role = attr(e, kAXRoleAttribute) ?: @"?";
    NSString* label = attr(e, kAXDescriptionAttribute) ?: attr(e, kAXTitleAttribute) ?: @"";
    NSString* value = attr(e, kAXValueAttribute);
    [out appendFormat:@"%*s%@ \"%@\"%@\n", depth * 2, "", role, label, value ? [@" = " stringByAppendingString:value] : @""];
    if (found && !*found && want && [role isEqualToString:@"AXButton"] && [label rangeOfString:want].location != NSNotFound)
        *found = (AXUIElementRef)CFRetain(e);
    CFTypeRef kids = NULL;
    if (AXUIElementCopyAttributeValue(e, kAXChildrenAttribute, &kids) == kAXErrorSuccess && kids)
    {
        for (id k in (__bridge NSArray*)kids)
            walk((__bridge AXUIElementRef)k, depth + 1, out, found, want);
        CFRelease(kids);
    }
}

int main(int argc, const char** argv)
{
    @autoreleasepool
    {
        if (argc < 3)
        {
            fprintf(stderr, "usage: ax-smoke <App.app> <button title>\n");
            return 1;
        }
        if (!AXIsProcessTrusted())
        {
            fprintf(stderr, "ax-smoke: this terminal needs Accessibility permission (System Settings > Privacy & Security)\n");
            return 2;
        }
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]];
        NSString* want = [NSString stringWithUTF8String:argv[2]];
        NSError* err = nil;
        NSRunningApplication* app = [NSWorkspace.sharedWorkspace launchApplicationAtURL:url
                                                                                options:NSWorkspaceLaunchNewInstance
                                                                          configuration:@{} error:&err];
        if (!app)
        {
            fprintf(stderr, "ax-smoke: cannot launch: %s\n", err.localizedDescription.UTF8String);
            return 1;
        }
        [NSThread sleepForTimeInterval:3.0];
        AXUIElementRef root = AXUIElementCreateApplication(app.processIdentifier);
        NSMutableString* before = [NSMutableString string];
        AXUIElementRef button = NULL;
        walk(root, 0, before, &button, want);
        printf("%s", before.UTF8String);
        int rc = 1;
        if (button && AXUIElementPerformAction(button, kAXPressAction) == kAXErrorSuccess)
        {
            [NSThread sleepForTimeInterval:1.0];
            NSMutableString* after = [NSMutableString string];
            walk(root, 0, after, NULL, nil);
            const BOOL changed = ![after isEqualToString:before];
            printf("pressed \"%s\": the tree %s\n", want.UTF8String, changed ? "changed" : "did not change");
            rc = changed ? 0 : 1;
            CFRelease(button);
        }
        else
            printf("no button \"%s\" to press\n", want.UTF8String);
        CFRelease(root);
        [app terminate];
        return rc;
    }
}
