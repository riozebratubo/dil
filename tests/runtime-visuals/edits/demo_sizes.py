import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('ui/main_screen.dil',
'''                Image {
                    id: shot
                    source: "images/photo.jpg"
                    fillMode: Image.PreserveAspectCrop
                    sourceSize.width: 240
                    sourceSize.height: 160
                }''',
'''                Image {
                    id: shot
                    source: "images/photo.jpg"
                    fillMode: Image.PreserveAspectCrop
                    sourceSize.width: 240
                    sourceSize.height: 160
                    Layout.fillWidth: true
                }''')

edit('ui/main_screen.dil',
'''                Image {
                    source: "images/photo.jpg"
                    fillMode: Image.PreserveAspectFit
                    Layout.preferredWidth: 90
                }''',
'''                Image {
                    source: "images/photo.jpg"
                    fillMode: Image.PreserveAspectFit
                    sourceSize.width: 120
                    sourceSize.height: 80
                    Layout.preferredWidth: 90
                    Layout.maximumWidth: 90
                }''')

edit('ui/main_screen.dil',
'''                Image {
                    source: "images/photo.jpg"
                    fillMode: Image.Tile
                    sourceSize.width: 60
                    sourceSize.height: 40
                    Layout.preferredWidth: 80
                }''',
'''                Image {
                    source: "images/photo.jpg"
                    fillMode: Image.Tile
                    sourceSize.width: 60
                    sourceSize.height: 40
                    Layout.preferredWidth: 80
                    Layout.maximumWidth: 80
                }''')

edit('ui/main_screen.dil',
'''                AnimatedImage {
                    id: spinner9
                    source: "images/spin.gif"
                    fillMode: Image.PreserveAspectFit
                    playing: root.page == 4
                    Layout.preferredWidth: 72
                }''',
'''                AnimatedImage {
                    id: spinner9
                    source: "images/spin.gif"
                    fillMode: Image.PreserveAspectFit
                    playing: root.page == 4
                    Layout.preferredWidth: 72
                    Layout.maximumWidth: 72
                }''')

edit('ui/main_screen.dil',
'''                Item {
                    Layout.preferredWidth: 56''',
'''                Item {
                    Layout.preferredWidth: 56
                    Layout.maximumWidth: 56''')

print('demo sizes done')
