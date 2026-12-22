import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    ComboBox {
        textRole: "text"
        model: [ { text: "A", value: 1 }, { text: "B", value: 2 } ]
    }
}
