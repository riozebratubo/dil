import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('ui/main_screen.dil',
'''    property bool grown:     false''',
'''    property bool bigWanted: false
    property bool grown:     false''')

edit('ui/main_screen.dil',
'''    // Two degrees a frame while the visuals page is up, and stopped otherwise:
    // proof that a rotation costs nothing but paint.''',
'''    // The big picture is asked for three seconds in rather than at startup, so
    // that it is decoded while the app is settled and drawing every frame --
    // which is where a decode on the frame thread would show.
    Timer {
        id: bigLater
        interval: 3000
        repeat: false
        running: true
        onTriggered: bigWanted = true
    }

    // Two degrees a frame while the visuals page is up, and stopped otherwise:
    // proof that a rotation costs nothing but paint.''')

edit('ui/main_screen.dil',
'''            Image {
                id: huge
                source: "images/big.jpg"
                asynchronous: false
                fillMode: Image.PreserveAspectCrop
                height: 72
            }''',
'''            Image {
                id: huge
                source: root.bigWanted ? "images/big.jpg" : ""
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
                height: 72
            }''')

edit('ui/main_screen.dil',
'''            // 1600 x 1200 of JPEG. Decoding that where the frame is drawn would
            // cost several frames, so `asynchronous` hands it to a worker: the
            // item is 0 x 0 and Loading until the pixels arrive, and the layout
            // runs again by itself when they do.''',
'''            // 1600 x 1200 of JPEG, asked for three seconds in. Decoding that
            // where the frame is drawn would cost several frames, so
            // `asynchronous` hands it to a worker: the item is 0 x 0 and Loading
            // until the pixels arrive, and the layout runs again by itself when
            // they do.''')

print('ok')
