"""One-off (2026-11-18): ColorPicker's writes moved out of native code.

dilc only sees a component's writes to its own properties when they are DIL
statements; a set_selectedColor() inside a `native` function left a binding
outside (`readonly property color picked: picker.selectedColor`) stale. The
native helpers now only compute; the DIL functions write.
"""
from pathlib import Path

p = Path("dil/controls/common/color_picker.dil")
s = p.read_text(encoding="utf-8")
start = s.index("    // A colour written from outside: taken in,")
end = s.index("    SaturationLightnessPicker {")
new = '''    // A colour written from outside: taken in, unless it is the one already held
    // (which would move the hue of a grey and feed itself back).
    function adopt() {
        let c: color = control.selectedColor
        if control.dil_same(control.dil_h, control.dil_s, control.dil_l, control.dil_a, c) { return }
        let keep: real = control.dil_h
        control.dil_h = control.dil_hslOf(c, keep, 0)
        control.dil_s = control.dil_hslOf(c, keep, 1)
        control.dil_l = control.dil_hslOf(c, keep, 2)
        control.dil_a = control.dil_hslOf(c, keep, 3)
    }

    // Something in the picker picked a colour: all four are set, the colour they
    // make becomes `selectedColor`, and `edited` says so when that changed it.
    // (Written here, not in the native helpers: dilc sees a write only in DIL,
    // and a binding on `selectedColor` outside would not hear one made there.)
    function pick(h: real, s: real, l: real, a: real) {
        let before: color = control.selectedColor
        control.dil_h = h
        control.dil_s = s
        control.dil_l = l
        control.dil_a = a
        control.selectedColor = control.dil_rgbaOf(h, s, l, a)
        if !Dil.colorEqual(before, control.selectedColor) {
            control.edited()
        }
    }

    // The colour the four make, as the square and the strips draw it.
    function dil_rgbaOf(h: real, s: real, l: real, a: real) -> color native {
        using namespace dil::colorpick;
        const Rgba r_ = to_rgba(Hsl{ (float)h, (float)s, (float)l, (float)a });
        return dil::Color::rgba((uint8_t)r_.r, (uint8_t)r_.g, (uint8_t)r_.b, (uint8_t)r_.a);
    }

    // Whether the four already make `c`.
    function dil_same(h: real, s: real, l: real, a: real, c: color) -> bool native {
        using namespace dil::colorpick;
        const Rgba r_ = to_rgba(Hsl{ (float)h, (float)s, (float)l, (float)a });
        return dil::Color::rgba((uint8_t)r_.r, (uint8_t)r_.g, (uint8_t)r_.b, (uint8_t)r_.a) == c;
    }

    // One of `c`'s hue (0), saturation (1), lightness (2) or alpha (3), a grey
    // keeping the hue `keep`.
    function dil_hslOf(c: color, keep: real, which: int) -> real native {
        using namespace dil::colorpick;
        const uint32_t u_ = c.u32();
        const Hsl n_ = from_rgba(Rgba{ (int)(u_ & 0xFFu), (int)((u_ >> 8) & 0xFFu),
                                       (int)((u_ >> 16) & 0xFFu), (int)((u_ >> 24) & 0xFFu) },
                                 (float)keep);
        return which == 0 ? n_.h : which == 1 ? n_.s : which == 2 ? n_.l : n_.a;
    }

'''
s = s[:start] + new + s[end:]
p.write_text(s, encoding="utf-8", newline="\r\n")
print("ok")
