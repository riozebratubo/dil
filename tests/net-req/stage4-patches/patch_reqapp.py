# Stage 4 in the build-check app: two `Request` elements beside the four
# `native` calls that were stages 1-3's, so the same APK proves both ways of
# making a declared request.
#
# The four existing buttons keep their order, so the tap coordinates in the
# stage 1-3 notes still point at them.
import io
import sys

p = 'tests/net-req/reqapp/reqapp.dil'
s = io.open(p, encoding='utf-8').read()


def rep(old, new):
    global s
    assert old in s, old[:70]
    s = s.replace(old, new, 1)


rep('''    property string moved:  ""''',
    '''    property string moved:  ""

    // What the two declared requests below write. Its own, because `status` is
    // computed from a dTr() and so has no setter a DIL handler can use.
    property string declaredLine: ""''')

rep('''    function fetch() native { app::fetch(self); }''',
    '''    // Stage 4: the same two requests again, declared rather than called. No
    // native block, no C++ at all -- the screen names a request by its id, sets
    // its fields like properties, and reads the answer in a handler.
    Request {
        id: declared
        request: "info"

        onFinished: {
            app.declaredLine = dTr("declared: {result.agent} at {result.host}")
            app.busy = false
        }
        onFailed: {
            app.declaredLine = dTr("declared: {failure} ({status})")
            app.busy = false
        }
    }

    // A file result, read as a path. `progress` moves the same bar the C++
    // path does, through the element rather than through progress_into().
    Request {
        id: declaredFile
        request: "image"

        onFinished: {
            app.declaredLine = dTr("declared file: {result.filename}")
            app.busy = false
        }
        onFailed: {
            app.declaredLine = dTr("declared file: {failure}")
            app.busy = false
        }
    }

    function fetch() native { app::fetch(self); }''')

rep('''    function postPhoto() native { app::post_photo(self); }''',
    '''    function postPhoto() native { app::post_photo(self); }

    function fetchDeclared()     { app.busy = true; declared.send() }
    function fetchDeclaredFile() { app.busy = true; declaredFile.send() }''')

# Two more buttons, under the four that were there, and the bar moves down.
rep('''            ProgressBar {
                id: bar
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: upload.bottom''',
    '''            // The element, with no C++ behind it.
            Button {
                id: declaredBtn
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: upload.bottom
                anchors.topMargin: 12
                enabled: !app.busy && !declared.busy
                text: declared.busy ? dTr("Asking...") : dTr("GET, declared")
                onClicked: { app.fetchDeclared() }
            }

            Button {
                id: declaredFileBtn
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: declaredBtn.bottom
                anchors.topMargin: 12
                enabled: !app.busy && !declaredFile.busy
                text: dTr("Download, declared")
                onClicked: { app.fetchDeclaredFile() }
            }

            ProgressBar {
                id: bar
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: declaredFileBtn.bottom''')

# The bar follows whichever of the three is moving.
rep('''                value: app.progress < 0 ? 0 : app.progress
                indeterminate: app.busy && app.progress < 0''',
    '''                value: declaredFile.busy
                       ? (declaredFile.progress < 0 ? 0 : declaredFile.progress)
                       : (app.progress < 0 ? 0 : app.progress)
                indeterminate: (app.busy && app.progress < 0) ||
                               (declaredFile.busy && declaredFile.progress < 0)''')

# ...and a line of its own for what the elements wrote, so the C++ path's
# `status` and the declared path's answer never overwrite each other.
rep('''            Label {
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: bar.bottom
                anchors.topMargin: 6
                text: app.moved
            }''',
    '''            Label {
                id: movedLine
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: bar.bottom
                anchors.topMargin: 6
                text: app.moved
            }

            Label {
                anchors.horizontalCenter: line.horizontalCenter
                anchors.top: movedLine.bottom
                anchors.topMargin: 6
                width: line.width
                wrapMode: "Wrap"
                text: app.declaredLine
            }''')

io.open(p, 'w', encoding='utf-8').write(s)
sys.stdout.write('patched ' + p + '\n')
