import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('ui/main_screen.dil')

p.rep(r'''// v9: models, on a page of their own. A C++ address book the app changes and
// announces row by row; a ListModel its handlers change; a list property and
// an int, each repeated.''', r'''// v9: models, on a page of their own. A C++ address book the app changes and
// announces row by row; a ListModel its handlers change; a list property and
// an int, each repeated. Stage 2, at the bottom of that page: blocks inside
// blocks, an if, a Loader choosing between two Components, and an
// Instantiator's Timers.''')

p.rep(r'''    property int            v9dots: 3
''', r'''    property int            v9dots: 3

    // v9 stage 2: which card the Loader shows, and the Instantiator's beats.
    property bool           v9long:  false
    property bool           v9beat:  false
    property int            v9beats: 0
''')

p.rep(r'''                    Button { text: "Dot"; onClicked: { root.v9dots += 1 } }
                    Button {
                        text: "No dot"
                        onClicked: {
                            if root.v9dots > 0 {
                                root.v9dots -= 1
                            }
                        }
                    }
                }
            }
        }''', r'''                    Button { text: "Dot"; onClicked: { root.v9dots += 1 } }
                    Button {
                        text: "No dot"
                        onClicked: {
                            if root.v9dots > 0 {
                                root.v9dots -= 1
                            }
                        }
                    }
                }

                // v9 stage 2: the basket again, each kind a row of one dot a
                // piece -- a block inside a block, whose count is the row's --
                // and "plenty" past four, an if inside the same copy.
                Text {
                    text: "The basket as dots: one a piece"
                    color: "#7d7d88"
                    pixelSize: 12
                }

                Column {
                    id: dotRows
                    spacing: 4
                    for f[fi] in fruitBasket {
                        Row {
                            spacing: 4
                            Text {
                                width: 64
                                text: f.name
                                color: "#e8e8ee"
                                pixelSize: 12
                            }
                            for k in 0..f.amount {
                                Rectangle {
                                    width: 12
                                    height: 12
                                    radius: 6
                                    color: f.tint
                                }
                            }
                            if f.amount > 4 {
                                Text {
                                    text: "plenty"
                                    color: "#7d7d88"
                                    pixelSize: 11
                                }
                            }
                        }
                    }
                }

                // A Loader choosing between two Components, and an
                // Instantiator whose Timers are nobody's children.
                HorizontalLayout {
                    height: 34
                    spacing: 8
                    Button {
                        text: root.v9long ? "Short card" : "Long card"
                        onClicked: { root.v9long = !root.v9long }
                    }
                    Button {
                        text: root.v9beat ? "Stop beats" : "Beats"
                        onClicked: { root.v9beat = !root.v9beat }
                    }
                }

                Component {
                    id: shortCard
                    Rectangle {
                        width: 200
                        height: 36
                        radius: 6
                        color: "#2a2a34"
                        Text {
                            x: 10
                            y: 9
                            text: root.contacts.get(0).name
                            color: "#e8e8ee"
                            pixelSize: 14
                        }
                    }
                }
                Component {
                    id: longCard
                    Rectangle {
                        property int opened: 0
                        width: modelsPage.width
                        height: 64
                        radius: 6
                        color: "#3a2f5a"
                        onClicked: opened += 1
                        Text {
                            x: 10
                            y: 8
                            text: "{root.contacts.get(0).name}, tapped {opened}"
                            color: "#e8e8ee"
                            pixelSize: 14
                        }
                        Text {
                            x: 10
                            y: 34
                            text: root.contacts.get(0).phone
                            color: "#b8b0d8"
                            pixelSize: 12
                        }
                    }
                }

                Loader {
                    id: cardLoader
                    sourceComponent: root.v9long ? longCard : shortCard
                }

                Text {
                    text: "{root.v9beats} beats"
                    color: "#7d7d88"
                    pixelSize: 12
                }

                Instantiator {
                    model: 3
                    active: root.v9beat
                    delegate: Timer {
                        interval: 400 + index * 150
                        running: true
                        repeat: true
                        onTriggered: root.v9beats += 1
                    }
                }
            }
        }''')
p.save()
print('ok')
