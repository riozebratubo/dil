# -*- coding: utf-8 -*-
import io

OLD = u'''                    // A five-pointed star, written as one contour that crosses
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
'''

NEW = u'''                    // A ten-point star: concave, so a fan over its outline
                    // would fill in every notch and the tessellator has to cut
                    // it properly.
                    Shape {
                        Layout.preferredWidth: 96
                        Layout.maximumWidth: 96

                        ShapePath {
                            fillColor: "#f0c05a"
                            strokeColor: "#f05a7a"
                            strokeWidth: 2
                            joinStyle: ShapePath.RoundJoin
                            startX: 48; startY: 6
                            PathLine { x: 58.0; y: 34.2 }
                            PathLine { x: 87.9; y: 35.0 }
                            PathLine { x: 64.2; y: 53.3 }
                            PathLine { x: 72.7; y: 82.0 }
                            PathLine { x: 48.0; y: 65.0 }
                            PathLine { x: 23.3; y: 82.0 }
                            PathLine { x: 31.8; y: 53.3 }
                            PathLine { x: 8.1;  y: 35.0 }
                            PathLine { x: 38.0; y: 34.2 }
                            PathLine { x: 48.0; y: 6.0 }
                        }
                    }

                    // The two fill rules, on the same two overlapping squares
                    // wound the same way: odd-even leaves the overlap out, and
                    // the winding rule fills it.
                    Shape {
                        Layout.preferredWidth: 96
                        Layout.maximumWidth: 96

                        ShapePath {
                            fillColor: "#2bd6c0"
                            strokeColor: "#00000000"
                            fillRule: ShapePath.OddEvenFill
                            startX: 6; startY: 10
                            PathLine { x: 46; y: 10 }
                            PathLine { x: 46; y: 50 }
                            PathLine { x: 6;  y: 50 }
                            PathLine { x: 6;  y: 10 }
                            PathMove { x: 26; y: 30 }
                            PathLine { x: 66; y: 30 }
                            PathLine { x: 66; y: 70 }
                            PathLine { x: 26; y: 70 }
                            PathLine { x: 26; y: 30 }
                        }
                    }
'''

p = 'ui/main_screen.dil'
s = io.open(p, encoding='utf-8', newline='').read()
assert s.count(OLD) == 1, s.count(OLD)
s = s.replace(OLD, NEW)

s = s.replace(
    u'text: "shapes: ring {root.ringPct}%, a concave star, an SVG path, and miter / round / bevel"',
    u'text: "shapes: ring {root.ringPct}%, a concave star, odd-even overlap, an SVG heart, and miter / round / bevel"')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
