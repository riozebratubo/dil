import QtQuick

Item {
    function show(text, n) { label.text = text + n }
    Text { id: label }
}
