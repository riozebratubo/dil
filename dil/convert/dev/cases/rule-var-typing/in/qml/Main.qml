import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    property var count: 0
    property var ratio: 1.5
    property var heading: "hello"
    property var on: true
    property url source: ""
    property double zoom: 1
    property var items: [ { name: "a", n: 1 }, { name: "b", n: 2 } ]
    Text { text: heading + count + items.length }
}
