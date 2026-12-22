import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    id: win
    Item { id: holder }
    Component.onCompleted: Qt.createComponent("Badge.qml").createObject(holder, {})
}
