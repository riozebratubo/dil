# -*- coding: utf-8 -*-
import io

p = 'ui/main_screen.dil'
s = io.open(p, encoding='utf-8', newline='').read()

pairs = [
# ---- the ring: centred at 42 with a radius of 38, to fit 84 dp -------------
(u'''                    Shape {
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
                    }''',
 u'''                    Shape {
                        Layout.preferredWidth: 84
                        Layout.maximumWidth: 84

                        ShapePath {
                            strokeColor: "#2a2a34"
                            strokeWidth: 10
                            fillColor: "#00000000"
                            capStyle: ShapePath.RoundCap
                            startX: 42; startY: 10
                            PathArc { x: 42; y: 86; radiusX: 38; radiusY: 38; clockwise: true }
                            PathArc { x: 42; y: 10; radiusX: 38; radiusY: 38; clockwise: true }
                        }

                        ShapePath {
                            strokeColor: "#7a5af0"
                            strokeWidth: 10
                            fillColor: "#00000000"
                            capStyle: ShapePath.RoundCap
                            startX: 42; startY: 10
                            PathArc {
                                x: 42 + 38 * Math.sin(root.ringPct * 0.062831853)
                                y: 48 - 38 * Math.cos(root.ringPct * 0.062831853)
                                radiusX: 38
                                radiusY: 38
                                useLargeArc: root.ringPct > 50
                                clockwise: true
                            }
                        }
                    }'''),

# ---- the star ---------------------------------------------------------------
(u'''                    Shape {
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
                    }''',
 u'''                    Shape {
                        Layout.preferredWidth: 84
                        Layout.maximumWidth: 84

                        ShapePath {
                            fillColor: "#f0c05a"
                            strokeColor: "#f05a7a"
                            strokeWidth: 2
                            joinStyle: ShapePath.RoundJoin
                            startX: 42; startY: 12
                            PathLine { x: 50.8; y: 35.9 }
                            PathLine { x: 76.2; y: 36.9 }
                            PathLine { x: 56.3; y: 52.6 }
                            PathLine { x: 63.2; y: 77.1 }
                            PathLine { x: 42.0; y: 63.0 }
                            PathLine { x: 20.8; y: 77.1 }
                            PathLine { x: 27.7; y: 52.6 }
                            PathLine { x: 7.8;  y: 36.9 }
                            PathLine { x: 33.2; y: 35.9 }
                            PathLine { x: 42.0; y: 12.0 }
                        }
                    }'''),

# ---- the overlap ------------------------------------------------------------
(u'''                    Shape {
                        Layout.preferredWidth: 96
                        Layout.maximumWidth: 96

                        ShapePath {
                            fillColor: "#2bd6c0"''',
 u'''                    Shape {
                        Layout.preferredWidth: 84
                        Layout.maximumWidth: 84

                        ShapePath {
                            fillColor: "#2bd6c0"'''),

# ---- the heart, scaled to the 84 it is given --------------------------------
(u'''                    Shape {
                        ShapePath {
                            fillColor: "#f05a7a"
                            strokeColor: "#00000000"
                            startX: 0; startY: 0
                            PathSvg {
                                path: "M 40 82 C -8 48 6 12 40 30 C 74 12 88 48 40 82 Z"
                            }
                        }
                    }''',
 u'''                    Shape {
                        Layout.preferredWidth: 84
                        Layout.maximumWidth: 84

                        ShapePath {
                            fillColor: "#f05a7a"
                            strokeColor: "#00000000"
                            startX: 0; startY: 0
                            PathSvg {
                                path: "M 42 78 C 0 45 12 12 42 30 C 72 12 84 45 42 78 Z"
                            }
                        }
                    }'''),
]

for old, new in pairs:
    assert s.count(old) == 1, (s.count(old), old[:60])
    s = s.replace(old, new)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
