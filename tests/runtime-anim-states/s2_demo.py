#!/usr/bin/env python3
"""v8 stage 2, demo: a physics card on the v8 page.

One property, `springOn`, flipped by a button, drives four things: a ball whose
x is moved by a Behavior with a SpringAnimation, a bar whose width follows
through a SmoothedAnimation, a bar whose width and colour follow through a
Behavior holding a plain NumberAnimation and ColorAnimation (compiled exactly as
`animate`), and a dot whose opacity blinks through `animate` with a delay,
three iterations and alternate direction.
"""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

D = "ui/main_screen.dil"

edit(D, '''    // v8 stage 1: what the animation page counts.
    property int    pulses:    0
    property string pulseNote: "tap the stage"
''', '''    // v8 stage 1: what the animation page counts.
    property int    pulses:    0
    property string pulseNote: "tap the stage"

    // v8 stage 2: what the physics card's bindings follow.
    property bool   springOn:  false
''')

edit(D, '''                SequentialAnimation {
                    id: beat
                    loops: Animation.Infinite''', '''                // v8 stage 2: Behavior. Every width, x and colour below is a
                // plain binding on `springOn`; the Behaviors make each change
                // move instead of jump -- on a spring, smoothed, along a curve --
                // and the dot's opacity blinks through `animate`'s delay,
                // iteration-count and direction.
                Rectangle {
                    id: physics
                    height: 120
                    color: "#1c1c24"
                    radius: 8

                    Rectangle {
                        id: springBall
                        x: root.springOn ? 250 : 10
                        y: 10
                        width: 24
                        height: 24
                        radius: 12
                        color: "#f08a3c"
                        Behavior on x { SpringAnimation { spring: 2; damping: 0.2; epsilon: 0.25 } }
                    }
                    Rectangle {
                        id: smoothBar
                        x: 10
                        y: 48
                        width: root.springOn ? 280 : 30
                        height: 16
                        radius: 8
                        color: "#5a9ae0"
                        Behavior on width { SmoothedAnimation { velocity: 300; maximumEasingTime: 300 } }
                    }
                    Rectangle {
                        id: curveBar
                        x: 10
                        y: 80
                        width: root.springOn ? 260 : 30
                        height: 16
                        radius: 8
                        color: root.springOn ? "#e05a5a" : "#5ae0a0"
                        Behavior on width { NumberAnimation { duration: 600; easing.type: Easing.OutElastic } }
                        Behavior on color { ColorAnimation { duration: 600 } }
                    }
                    Rectangle {
                        id: blinker
                        x: 300
                        y: 76
                        width: 24
                        height: 24
                        radius: 12
                        color: "#c05ae0"
                        opacity: root.springOn ? 1 : 0.2
                        animate opacity {
                            duration: 250ms; delay: 150ms; iteration-count: 3
                            direction: alternate; easing: ease-in-out-sine
                        }
                    }
                }

                Button {
                    height: 34
                    text: root.springOn ? "Back" : "Spring"
                    onClicked: { root.springOn = !root.springOn }
                }

                SequentialAnimation {
                    id: beat
                    loops: Animation.Infinite''')
