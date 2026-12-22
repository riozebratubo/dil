import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    width: 360
    height: 640
    title: "Demo"

    Rectangle {
        anchors.fill: parent
        color: "#336699"
        Text {
            anchors.centerIn: parent
            text: qsTr("Hello")
            color: "white"
        }
    }
}
