# -*- coding: utf-8 -*-
import io

ANCHOR = u'''                // The colour effects, over flat swatches rather than over a'''

BLOCK = u'''                // Which way up each kind of layer comes back. Every tile is
                // amber across its top quarter and teal below, and goes
                // through a path that should change nothing: a plain layer, a
                // blur of radius 0, a shadow with no colour, a colorize of 0
                // and a shader that returns what it reads. A layer drawn back
                // the wrong way up shows its amber at the bottom.
                HorizontalLayout {
                    height: 40
                    spacing: 8

                    Rectangle {
                        color: "#2bd6c0"
                        Layout.fillWidth: true
                        layer.enabled: true
                        Rectangle { x: 0; y: 0; width: parent.width; height: 10; color: "#f0c05a" }
                    }
                    Rectangle {
                        color: "#2bd6c0"
                        Layout.fillWidth: true
                        layer.enabled: true
                        layer.effect: Layer.Blur
                        layer.radius: 0
                        Rectangle { x: 0; y: 0; width: parent.width; height: 10; color: "#f0c05a" }
                    }
                    Rectangle {
                        color: "#2bd6c0"
                        Layout.fillWidth: true
                        layer.enabled: true
                        layer.effect: Layer.Shadow
                        layer.radius: 0
                        layer.color: "#00000000"
                        Rectangle { x: 0; y: 0; width: parent.width; height: 10; color: "#f0c05a" }
                    }
                    Rectangle {
                        color: "#2bd6c0"
                        Layout.fillWidth: true
                        layer.enabled: true
                        layer.effect: Layer.Colorize
                        layer.amount: 0
                        Rectangle { x: 0; y: 0; width: parent.width; height: 10; color: "#f0c05a" }
                    }
                    Rectangle {
                        color: "#2bd6c0"
                        Layout.fillWidth: true
                        Rectangle { x: 0; y: 0; width: parent.width; height: 10; color: "#f0c05a" }
                        ShaderEffect {
                            fragment
                            {
                                void main() { fColor = texture(source, dil_TexCoord0); }
                            }
                        }
                    }
                }

'''

p = 'ui/main_screen.dil'
s = io.open(p, encoding='utf-8', newline='').read()
assert s.count(ANCHOR) == 1, s.count(ANCHOR)
s = s.replace(ANCHOR, BLOCK + ANCHOR)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
