import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Card { id: card }
    Component.onCompleted: card.show("hi", 3)
}
