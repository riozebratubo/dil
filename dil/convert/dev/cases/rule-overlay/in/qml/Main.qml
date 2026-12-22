import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Popup {
        id: pop
        parent: Overlay.overlay
        width: Overlay.overlay ? Overlay.overlay.width - 20 : 100
        height: 40
    }
}
