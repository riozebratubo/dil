import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

# A picture holds no children in DIL; a label over one goes in an Item beside it.
edit('ui/main_screen.dil',
'''                BorderImage {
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
                }''',
'''                Item {
                    BorderImage {
                        anchors.fill: parent
                        source: "images/panel9.png"
                        border.left: 16
                        border.top: 16
                        border.right: 16
                        border.bottom: 16
                    }
                    Text {
                        x: 14
                        y: 30
                        text: "nine-slice, any size"
                        color: "#d8d8e2"
                        pixelSize: 12
                    }
                }

                Item {
                    Layout.preferredWidth: 56
                    Image {
                        anchors.fill: parent
                        source: "image://swatch/6fbf5f"
                        fillMode: Image.Stretch
                    }
                    Text { x: 4; y: 32; text: "C++"; color: "#0d2410"; pixelSize: 12 }
                }''')

print('demo fixed')
