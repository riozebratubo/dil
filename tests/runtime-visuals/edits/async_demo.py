import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

# The comment before the pictures was indented as if the block were one level
# deeper than it is.
edit('ui/main_screen.dil',
'''                // Pictures. A JPEG, a GIF played frame by frame, and a PNG cut
            // into nine pieces so its corners keep their shape at any size --
            // all three decoded by DIL, none of them by a library.
            Text {''',
'''            // Pictures. A JPEG, a GIF played frame by frame, and a PNG cut
            // into nine pieces so its corners keep their shape at any size --
            // all three decoded by DIL, none of them by a library.
            Text {''')

edit('ui/main_screen.dil',
'''            // Markup. The first is a literal, which dilc parsed at build time
                // into a plain string and its runs; the second is built while it
                // runs, so it is a RichText and reads the tags itself.
                Rectangle {''',
'''            // Markup. The first is a literal, which dilc parsed at build time
            // into a plain string and its runs; the second is built while it
            // runs, so it is a RichText and reads the tags itself.
            Rectangle {''')

# A big picture, decoded on a worker.
edit('ui/main_screen.dil',
'''                Item {
                    Layout.preferredWidth: 56
                    Layout.maximumWidth: 56
                    Image {
                        anchors.fill: parent
                        source: "image://swatch/6fbf5f"
                        fillMode: Image.Stretch
                    }
                    Text { x: 4; y: 32; text: "C++"; color: "#0d2410"; pixelSize: 12 }
                }
            }
''',
'''                Item {
                    Layout.preferredWidth: 56
                    Layout.maximumWidth: 56
                    Image {
                        anchors.fill: parent
                        source: "image://swatch/6fbf5f"
                        fillMode: Image.Stretch
                    }
                    Text { x: 4; y: 32; text: "C++"; color: "#0d2410"; pixelSize: 12 }
                }
            }

            // 1600 x 1200 of JPEG. Decoding that where the frame is drawn would
            // cost several frames, so `asynchronous` hands it to a worker: the
            // item is 0 x 0 and Loading until the pixels arrive, and the layout
            // runs again by itself when they do.
            Text {
                text: "big {huge.naturalWidth} x {huge.naturalHeight} px, status {huge.status} ({huge.status == 1 ? \\"ready\\" : huge.status == 2 ? \\"loading\\" : \\"other\\"}), decoded off the frame thread"
                wrapMode: Text.WordWrap
                pixelSize: 11
                color: "#7d7d88"
            }

            Image {
                id: huge
                source: "images/big.jpg"
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
                height: 72
            }
''')

print('ok')
