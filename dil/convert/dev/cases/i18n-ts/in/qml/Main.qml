import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Text { text: qsTr("Hello") }
    Text { text: qsTr("%n file(s)", "", 2) }
}
