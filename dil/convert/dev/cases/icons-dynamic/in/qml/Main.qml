import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    property string which: "star"
    Image { source: "qrc:/icons/" + which + ".svg"; width: 24; height: 24 }
    Repeater {
        model: 3
        delegate: Image { source: "qrc:/icons/star.svg" }
    }
    Text { text: "\uf015"; font.family: "Font Awesome 6 Free" }
}
