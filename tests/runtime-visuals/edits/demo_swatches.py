# -*- coding: utf-8 -*-
import io

OLD = u'''                HorizontalLayout {
                    height: 64
                    spacing: 12

                    // One hue, keeping each pixel's lightness.
                    Image {
                        Layout.preferredWidth: 80
                        Layout.maximumWidth: 80
                        source: "images/photo.jpg"
                        sourceSize.width: 120
                        sourceSize.height: 80
                        fillMode: Image.PreserveAspectCrop
                        layer.enabled: true
                        layer.effect: Layer.Colorize
                        layer.color: "#2bd6c0"
                        layer.amount: 1
                    }

                    Image {
                        Layout.preferredWidth: 80
                        Layout.maximumWidth: 80
                        source: "images/photo.jpg"
                        sourceSize.width: 120
                        sourceSize.height: 80
                        fillMode: Image.PreserveAspectCrop
                        layer.enabled: true
                        layer.effect: Layer.Brightness
                        layer.amount: 0.45
                    }

                    Image {
                        source: "images/photo.jpg"
                        sourceSize.width: 120
                        sourceSize.height: 80
                        fillMode: Image.PreserveAspectCrop
                        layer.enabled: true
                        layer.effect: Layer.Contrast
                        layer.amount: 0.6
                    }
                }
'''

NEW = u'''                // The colour effects, over flat swatches rather than over a
                // photograph: what each one should come to is then arithmetic,
                // and tools\\dil-v7\\effect-measure.py reads it back out of a
                // screenshot. Mid grey in, and:
                //
                //   colorize   #808080 tinted #2bd6c0 at 1   -> #2bd6c0
                //   brightness #808080 towards white by 0.4  -> #b3b3b3
                //   contrast   #666666 and #999999 at 0.5    -> #4d4d4d, #b3b3b3
                //   shader     #f0c05a with u0 = 0.5         -> #78c02d
                HorizontalLayout {
                    height: 48
                    spacing: 8

                    Rectangle {
                        color: "#808080"
                        layer.enabled: true
                        layer.effect: Layer.Colorize
                        layer.color: "#2bd6c0"
                        layer.amount: 1
                    }

                    Rectangle {
                        color: "#808080"
                        layer.enabled: true
                        layer.effect: Layer.Brightness
                        layer.amount: 0.4
                    }

                    Rectangle {
                        color: "#666666"
                        layer.enabled: true
                        layer.effect: Layer.Contrast
                        layer.amount: 0.5
                    }

                    Rectangle {
                        color: "#999999"
                        layer.enabled: true
                        layer.effect: Layer.Contrast
                        layer.amount: 0.5
                    }

                    // A shader of the screen's own: the red channel turned down
                    // and the blue up by however far u0 has gone.
                    Rectangle {
                        color: "#f0c05a"
                        ShaderEffect {
                            u0: 0.5
                            fragment {
                                void main()
                                {
                                    lowp vec4 t = texture(source, dil_TexCoord0);
                                    fColor = vec4(t.r * (1.0 - u0), t.g, t.b * u0, t.a);
                                }
                            }
                        }
                    }
                }

                // The same three over a photograph, which is what they are for.
                HorizontalLayout {
                    height: 56
                    spacing: 12

                    Image {
                        source: "images/photo.jpg"
                        sourceSize.width: 120
                        sourceSize.height: 80
                        fillMode: Image.PreserveAspectCrop
                        layer.enabled: true
                        layer.effect: Layer.Colorize
                        layer.color: "#2bd6c0"
                        layer.amount: 1
                    }

                    Image {
                        source: "images/photo.jpg"
                        sourceSize.width: 120
                        sourceSize.height: 80
                        fillMode: Image.PreserveAspectCrop
                        layer.enabled: true
                        layer.effect: Layer.Brightness
                        layer.amount: 0.45
                    }

                    Image {
                        source: "images/photo.jpg"
                        sourceSize.width: 120
                        sourceSize.height: 80
                        fillMode: Image.PreserveAspectCrop
                        layer.enabled: true
                        layer.effect: Layer.Contrast
                        layer.amount: 0.6
                    }
                }
'''

p = 'ui/main_screen.dil'
s = io.open(p, encoding='utf-8', newline='').read()
assert s.count(OLD) == 1, s.count(OLD)
s = s.replace(OLD, NEW)

# The animated shader strip already below stays, but its comment should not
# claim to be the only one.
s = s.replace(
    u'''                // A shader of the screen's own, over the picture: the red
                // channel turned down and the green up by however far the
                // counter has gone.''',
    u'''                // The same shader over the picture, with u0 driven by the
                // clock rather than fixed.''')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
