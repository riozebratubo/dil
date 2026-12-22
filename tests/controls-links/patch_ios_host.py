"""On iOS: links (custom schemes and Universal Links) and the
share extension's hand-off, through the UIKit layer to the host. Kept as the
record of the edit; run once from the repo root. Built on the next Mac build."""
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

patch('dil/support/ios/dil_view_uikit.h', [
('''    void (*open_files)(const std::vector<std::string>& paths) = nullptr;
''', '''    void (*open_files)(const std::vector<std::string>& paths) = nullptr;
    // A link the app was opened with -- one of its schemes, or a Universal Link (an https URL its associated
    // domains claim). Null: such links go to open_files as they are, as before.
    void (*open_url)(const std::string& url) = nullptr;
'''),
])

patch('dil/support/ios/dil_view_uikit.mm', [
('''        NSURL* u = c.URL;
        if (!u.isFileURL)
        {
            // A link the app was opened with: handed to the app as it is.
            paths.push_back(std::string(u.absoluteString.UTF8String ?: ""));
            continue;
        }''', '''        NSURL* u = c.URL;
        if (!u.isFileURL)
        {
            // A link the app was opened with: handed to the app as it is.
            const std::string link(u.absoluteString.UTF8String ?: "");
            if (ios::g_cb.open_url)
                ios::g_cb.open_url(link);
            else
                paths.push_back(link);
            continue;
        }'''),
('''    if (options.URLContexts.count)
        deliver_urls(options.URLContexts);
    ios::loop::request();
}
''', '''    if (options.URLContexts.count)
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
'''),
])

patch('dil/app/dil_app_ios.mm', [
('''    cb.life = [](ios::Life l) {
        if (g_loop)
            g_loop->life = l;
        ios::state().life = l;
        wake_loop();
    };''', '''    cb.life = [](ios::Life l) {
        if (g_loop)
            g_loop->life = l;
        ios::state().life = l;
#if DIL_INBOUND
        // What the share extension left while the app was away.
        if (l == ios::Life::Active && g_loop && g_loop->first_shown)
            dil::platform::inbound_resume();
#endif
        wake_loop();
    };
#if DIL_INBOUND
    // dil_app(... LINKS / SHARE_IN): a link, or the share extension's hand-off. Before the first frame it is
    // what started the app.
    cb.open_url = [](const std::string& url) {
        if (!dil::platform::inbound_open_url(url))
            dil::platform::deliver_link(url, !(g_loop && g_loop->first_shown));
        wake_loop();
    };
#endif'''),
])
print('patched')
