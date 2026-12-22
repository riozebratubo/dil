# -*- coding: utf-8 -*-
import io

BLOCK = u'''
                // v7 stage 5: shapes. A progress ring swept by the same counter
                // the rest of the page uses, a concave star to show the
                // tessellator, a heart written as an SVG path, and the three
                // joins side by side.
                Text {
                    text: "shapes: ring {root.ringPct}%, a concave star, an SVG path, and miter / round / bevel"
                    wrapMode: Text.WordWrap
                    pixelSize: 11
                    color: "#7d7d88"
                }

                HorizontalLayout {
                    height: 96
                    spacing: 8

                    // The ring. Two arcs: the track all the way round, and the
                    // sweep on top of it, both stroked and neither filled.
                    Shape {
                        Layout.preferredWidth: 96
                        Layout.maximumWidth: 96

                        ShapePath {
                            strokeColor: "#2a2a34"
                            strokeWidth: 10
                            fillColor: "#00000000"
                            capStyle: ShapePath.RoundCap
                            startX: 48; startY: 8
                            PathArc { x: 48; y: 88; radiusX: 40; radiusY: 40; clockwise: true }
                            PathArc { x: 48; y: 8;  radiusX: 40; radiusY: 40; clockwise: true }
                        }

                        ShapePath {
                            strokeColor: "#7a5af0"
                            strokeWidth: 10
                            fillColor: "#00000000"
                            capStyle: ShapePath.RoundCap
                            startX: 48; startY: 8
                            PathArc {
                                x: 48 + 40 * Math.sin(root.ringPct * 0.062831853)
                                y: 48 - 40 * Math.cos(root.ringPct * 0.062831853)
                                radiusX: 40
                                radiusY: 40
                                useLargeArc: root.ringPct > 50
                                clockwise: true
                            }
                        }
                    }

                    // A five-pointed star, written as one contour that crosses
                    // itself: what the two fill rules disagree about, and what a
                    // fan over the outline cannot draw at all.
                    Shape {
                        Layout.preferredWidth: 96
                        Layout.maximumWidth: 96

                        ShapePath {
                            fillColor: "#f0c05a"
                            strokeColor: "#f05a7a"
                            strokeWidth: 2
                            fillRule: ShapePath.OddEvenFill
                            startX: 48; startY: 6
                            PathLine { x: 73; y: 84 }
                            PathLine { x: 7;  y: 36 }
                            PathLine { x: 89; y: 36 }
                            PathLine { x: 23; y: 84 }
                            PathLine { x: 48; y: 6 }
                        }
                    }

                    // A heart, as an SVG path string: two cubics and a close.
                    Shape {
                        ShapePath {
                            fillColor: "#f05a7a"
                            strokeColor: "#00000000"
                            startX: 0; startY: 0
                            PathSvg {
                                path: "M 40 82 C -8 48 6 12 40 30 C 74 12 88 48 40 82 Z"
                            }
                        }
                    }
                }

                // The three joins on the same corner, and the three caps on the
                // same line: what a screenshot can be measured against.
                Shape {
                    height: 64

                    ShapePath {
                        strokeColor: "#2bd6c0"
                        strokeWidth: 12
                        fillColor: "#00000000"
                        joinStyle: ShapePath.MiterJoin
                        startX: 10; startY: 52
                        PathLine { x: 34; y: 14 }
                        PathLine { x: 58; y: 52 }
                    }
                    ShapePath {
                        strokeColor: "#2bd6c0"
                        strokeWidth: 12
                        fillColor: "#00000000"
                        joinStyle: ShapePath.RoundJoin
                        startX: 78; startY: 52
                        PathLine { x: 102; y: 14 }
                        PathLine { x: 126; y: 52 }
                    }
                    ShapePath {
                        strokeColor: "#2bd6c0"
                        strokeWidth: 12
                        fillColor: "#00000000"
                        joinStyle: ShapePath.BevelJoin
                        startX: 146; startY: 52
                        PathLine { x: 170; y: 14 }
                        PathLine { x: 194; y: 52 }
                    }

                    ShapePath {
                        strokeColor: "#f0c05a"
                        strokeWidth: 10
                        fillColor: "#00000000"
                        capStyle: ShapePath.FlatCap
                        startX: 214; startY: 18
                        PathLine { x: 264; y: 18 }
                    }
                    ShapePath {
                        strokeColor: "#f0c05a"
                        strokeWidth: 10
                        fillColor: "#00000000"
                        capStyle: ShapePath.SquareCap
                        startX: 214; startY: 34
                        PathLine { x: 264; y: 34 }
                    }
                    ShapePath {
                        strokeColor: "#f0c05a"
                        strokeWidth: 10
                        fillColor: "#00000000"
                        capStyle: ShapePath.RoundCap
                        startX: 214; startY: 50
                        PathLine { x: 264; y: 50 }
                    }
                }
'''

ANCHOR = u'''                HorizontalLayout {
                    height: 34
                    spacing: 8

                    Button {
                        text: root.grown ? "Shrink" : "Grow"'''

p = 'ui/main_screen.dil'
s = io.open(p, encoding='utf-8', newline='').read()
assert s.count(ANCHOR) == 1, s.count(ANCHOR)
s = s.replace(ANCHOR, BLOCK + u'\n' + ANCHOR)

# The counter the ring is swept by: the clock, so it moves on its own.
OLD = u'''    property bool bigWanted: false'''
NEW = u'''    property bool bigWanted: false
    property int  ringPct:   (seconds * 5) % 101'''
assert s.count(OLD) == 1
s = s.replace(OLD, NEW)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
