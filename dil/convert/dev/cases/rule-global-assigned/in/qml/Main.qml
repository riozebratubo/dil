import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Component.onCompleted: Style.size = 20
    Text { text: "x"; font.pixelSize: Style.size }
}
