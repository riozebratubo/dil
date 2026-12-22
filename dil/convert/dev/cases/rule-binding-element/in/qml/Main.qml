import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    property bool wide: true
    Rectangle { id: box; width: 10; height: 10; color: "white" }
    Binding { target: box; property: "color"; value: wide ? "red" : "blue"; when: true }
}
