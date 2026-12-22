"""Samples/links opens a page from a link and shares one."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))
app = os.path.join(root, 'samples', 'links')


def patch(rel, pairs):
    p = os.path.join(app, rel)
    s = open(p, encoding='utf-8').read()
    for a, b in pairs:
        if a not in s and b in s:
            continue
        assert s.count(a) == 1, (rel, a[:80])
        s = s.replace(a, b, 1)
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('patched', rel)


patch('CMakeLists.txt', [("""    LINKS    dillinks: https://example.com/links
""", """    LINKS    dillinks: https://example.com/links
    # A link opens a page: Nav.open(url) against links.nav.
    ROUTES   ${CMAKE_CURRENT_SOURCE_DIR}/links.nav
""")])

patch('links_sample.dil', [
    ("""//   Links    the link that started the app (launchUrl) and every one since:
//            links:// (a custom scheme) and https://example.com/links (a
//            verified link, inert until the site serves gen/links/*)
""", """//   Links    the link that started the app (launchUrl) and every one since:
//            links:// (a custom scheme) and https://example.com/links (a
//            verified link, inert until the site serves gen/links/*); a link
//            that names a route (links.nav: item/42, note/hello) opens its
//            page, made when it is opened, and a page's "Copy its link"
//            builds the link back (Nav.itemUrl)
"""),
    ("""//   adb shell am start -a android.intent.action.VIEW -d "dillinks://item/42"
""", """//   adb shell am start -a android.intent.action.VIEW -d "dillinks://item/42"
//   adb shell am start -a android.intent.action.VIEW -d "dillinks://note/hello%20there"
"""),
    ("""        onLinkOpened: { app.note("link " + url) }""",
     """        // A link that names a route opens its page (the link that started
        // the app comes here too); any other is only noted.
        onLinkOpened: {
            const routed = Nav.open(url)
            app.note((routed ? "opened " : "link ") + url)
            if routed { app.tab = 0 }
        }"""),
    ("""            StackLayout {
                width: fill
                height: content
                currentIndex: app.tab

                // ---- links ------------------------------------------------------

                VerticalLayout {
                    width: fill
                    height: content
                    padding: 12
                    spacing: 8

                    Text {
                        width: fill
                        color: Theme.onSurface
                        wrapMode: Text.Wrap
                        text: dTr("Started by: {inbound.launchUrl == \\"\\" ? \\"(the launcher)\\" : inbound.launchUrl}")
                    }
                    Text {
                        width: fill
                        color: Theme.onSurface
                        wrapMode: Text.Wrap
                        text: dTr("{inbound.linkCount} links; the last {inbound.lastUrl}")
                    }
                }
""", """            StackLayout {
                width: fill
                height: content
                currentIndex: app.tab

                // ---- links: the pages a link opens go on this stack ----------------

                StackView {
                    id: linkStack
                    width: fill
                    height: 260
                    initialItem: linksHome

                    Page {
                        id: linksHome
                        VerticalLayout {
                            width: fill
                            height: content
                            padding: 12
                            spacing: 8

                            Text {
                                width: fill
                                color: Theme.onSurface
                                wrapMode: Text.Wrap
                                text: dTr("Started by: {inbound.launchUrl == \\"\\" ? \\"(the launcher)\\" : inbound.launchUrl}")
                            }
                            Text {
                                width: fill
                                color: Theme.onSurface
                                wrapMode: Text.Wrap
                                text: dTr("{inbound.linkCount} links; the last {inbound.lastUrl}")
                            }
                            Flow {
                                width: fill
                                spacing: 8
                                Button { text: dTr("Item 7"); onClicked: { Nav.item(7) } }
                                Button { text: dTr("A note"); onClicked: { Nav.note("from the app") } }
                            }
                        }
                    }
                }
"""),
    ("""LinksSample : Item {
    id: app
""", """// A page a link opens: nobody writes one, so each is made when its route is
// opened and goes when it is popped.
ItemPage : Page {
    id: page
    property int itemId: 0
    VerticalLayout {
        width: fill
        padding: 12
        spacing: 8
        Text { text: dTr("Item {page.itemId}"); color: Theme.onSurface; fontSize: Theme.titleFontSize }
        Flow {
            width: fill
            spacing: 8
            Button { text: dTr("Next item"); onClicked: { Nav.item(page.itemId + 1) } }
            Button { text: dTr("Copy its link"); onClicked: { Clipboard.setText(Nav.itemUrl(page.itemId)) } }
            Button { text: dTr("Back"); onClicked: { Nav.back() } }
        }
        Text { text: Nav.itemUrl(page.itemId); color: Theme.onSurfaceVariant }
    }
}

NotePage : Page {
    id: page
    required property string body
    VerticalLayout {
        width: fill
        padding: 12
        spacing: 8
        Text { width: fill; wrapMode: Text.Wrap; text: page.body; color: Theme.onSurface }
        Button { text: dTr("Back"); onClicked: { Nav.back() } }
    }
}

LinksSample : Item {
    id: app
"""),
    ("""    ApplicationWindow {
        anchors.fill: parent
""", """    Navigator { routes: Nav; stack: linkStack }

    ApplicationWindow {
        anchors.fill: parent
"""),
])
