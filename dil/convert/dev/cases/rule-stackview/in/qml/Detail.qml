import QtQuick
import QtQuick.Controls

Page {
    Button { text: "back"; onClicked: stack.pop() }
}
