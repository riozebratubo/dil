import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

page = '''            // Pictures. A JPEG, a GIF played frame by frame, and a PNG cut
            // into nine pieces so its corners keep their shape at any size --
            // all three decoded by DIL, none of them by a library.
            Text {
                text: "photo {shot.naturalWidth} x {shot.naturalHeight} px decoded, painted {shot.paintedWidth.toFixed(0)} x {shot.paintedHeight.toFixed(0)} dp, status {shot.status}; spin frame {spinner9.currentFrame} of {spinner9.frameCount}"
                wrapMode: Text.WordWrap
                pixelSize: 11
                color: "#7d7d88"
            }

            HorizontalLayout {
                height: 96
                spacing: 8

                Image {
                    id: shot
                    source: "images/photo.jpg"
                    fillMode: Image.PreserveAspectCrop
                    sourceSize.width: 240
                    sourceSize.height: 160
                }
                Image {
                    source: "images/photo.jpg"
                    fillMode: Image.PreserveAspectFit
                    Layout.preferredWidth: 90
                }
                Image {
                    source: "images/photo.jpg"
                    fillMode: Image.Tile
                    sourceSize.width: 60
                    sourceSize.height: 40
                    Layout.preferredWidth: 80
                }
            }

            HorizontalLayout {
                height: 84
                spacing: 8

                AnimatedImage {
                    id: spinner9
                    source: "images/spin.gif"
                    fillMode: Image.PreserveAspectFit
                    playing: root.page == 4
                    Layout.preferredWidth: 72
                }

                BorderImage {
                    source: "images/panel9.png"
                    border.left: 16
                    border.top: 16
                    border.right: 16
                    border.bottom: 16
                    Text {
                        x: 14
                        y: 30
                        text: "nine-slice, any size"
                        color: "#d8d8e2"
                        pixelSize: 12
                    }
                }

                Image {
                    source: "image://swatch/6fbf5f"
                    fillMode: Image.Stretch
                    Layout.preferredWidth: 56
                    Text { x: 4; y: 32; text: "C++"; color: "#0d2410"; pixelSize: 12 }
                }
            }

'''

edit('ui/main_screen.dil',
"            // Markup. The first is a literal, which dilc parsed at build time",
page + "            // Markup. The first is a literal, which dilc parsed at build time")

print('demo images page added')
