import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    StackView {
        id: stack
        anchors.fill: parent
        initialItem: Page {
            id: home
            Button { text: "go"; onClicked: stack.push("Detail.qml", {}) }
        }
    }
}
