pragma Singleton
import QtQuick

QtObject {
    property Window window
    readonly property bool portrait: window ? window.width < window.height : false
}
