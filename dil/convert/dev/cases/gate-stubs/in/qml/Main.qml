import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Rectangle {
        id: box
        width: 100
        height: 50
        color: "red"
        bogusProperty: 5
        Text { text: "ok" }
    }
    VideoSurface { width: 10 }
}
