import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    property real hold: 0.25
    Rectangle {
        width: 50; height: 50
        TapHandler { longPressThreshold: 0.5 }
    }
    Rectangle {
        width: 50; height: 50
        TapHandler { longPressThreshold: hold * 2 }
    }
}
