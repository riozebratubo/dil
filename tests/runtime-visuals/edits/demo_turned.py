# -*- coding: utf-8 -*-
import io

ANCHOR = u'''                // Which way up each kind of layer comes back. Every tile is'''

BLOCK = u'''                // Turned 20 degrees: the same card without a layer, with one,
                // and with one and a child wider than itself that it clips.
                // With a layer the card is drawn upright and then turned as a
                // picture, so the first two should look alike, and the third
                // clips along its turned edges -- which a scissor alone cannot
                // do. The three are 176 dp apart, a whole number of pixels on a
                // 2.75 display, so tools\\dil-v7\\effect-measure.py can lay one
                // over another.
                HorizontalLayout {
                    height: 100
                    spacing: 26

                    Item {
                        Layout.preferredWidth: 150
                        Layout.maximumWidth: 150
                        Rectangle {
                            x: 25; y: 20; width: 100; height: 60
                            color: "#7a5af0"
                            radius: 8
                            rotation: 20
                            Text { x: 14; y: 20; text: "turned"; color: "#ffffff"; pixelSize: 14 }
                        }
                    }
                    Item {
                        Layout.preferredWidth: 150
                        Layout.maximumWidth: 150
                        Rectangle {
                            x: 25; y: 20; width: 100; height: 60
                            color: "#7a5af0"
                            radius: 8
                            rotation: 20
                            layer.enabled: true
                            Text { x: 14; y: 20; text: "turned"; color: "#ffffff"; pixelSize: 14 }
                        }
                    }
                    Item {
                        Layout.preferredWidth: 150
                        Layout.maximumWidth: 150
                        Rectangle {
                            x: 25; y: 20; width: 100; height: 60
                            color: "#7a5af0"
                            rotation: 20
                            clip: true
                            layer.enabled: true
                            Rectangle { x: -30; y: 22; width: 160; height: 16; color: "#f0c05a" }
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
