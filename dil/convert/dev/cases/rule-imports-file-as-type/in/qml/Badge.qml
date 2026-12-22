import QtQuick

// A badge.
Rectangle {
    property string label: ""
    radius: 8
    width: 60
    height: 24
    Text { text: label }
}
