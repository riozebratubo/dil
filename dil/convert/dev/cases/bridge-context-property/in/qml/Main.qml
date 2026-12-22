import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Text { text: Backend.greeting + " " + Backend.add(2, 3) }
    Button { text: "Go"; onClicked: Backend.reset() }
    Connections { target: Backend; function onGreetingChanged() { console.log("changed") } }
}
