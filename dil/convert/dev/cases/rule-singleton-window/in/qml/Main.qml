import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Text { text: Shell.portrait ? "tall" : "wide" }
}
