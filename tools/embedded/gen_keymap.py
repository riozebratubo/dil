#!/usr/bin/env python3
"""Writes the keyboard layouts a board with no window system types by: one table, two
languages.

    python tools/embedded/gen_keymap.py <dil checkout> [<rdil checkout>]

    -> dil/embedded/dil_keymap_tables.inc            (C++, read by dil_keymap.h)
    -> crates/rdil-host-embedded/src/keymap_tables.rs (Rust, the same tables)

A layout is three levels -- plain, Shift, AltGr -- over the 49 keys that type something,
in the order of SLOTS below (evdev key codes, by row). A key that types nothing at a level
is "none"; a dead key is "dead_<accent>", carried as the accent's combining mark. The
compositions (dead key, then a letter) are Unicode's own, read from unicodedata.

To add a layout: a block in LAYOUTS, run this, build. The layouts here were written from
the standard national layouts as Windows and X ship them, not typed on: a key that comes
out wrong is one token below to change.
"""
import sys
import unicodedata

# evdev codes: the number row with the key left of 1, the three letter rows with the keys
# right of them, the 102nd key (left of Z on an ISO board), and ABNT2's extra key.
SLOTS = ([41] + list(range(2, 14)) + list(range(16, 28)) + list(range(30, 41)) + [43] + [86]
         + list(range(44, 54)) + [89])
assert len(SLOTS) == 49

DEAD = {"grave": 0x300, "acute": 0x301, "circumflex": 0x302, "tilde": 0x303, "diaeresis": 0x308,
        "ring": 0x30A, "caron": 0x30C, "cedilla": 0x327}
# what a dead key types alone (followed by a space, or by itself)
SPACING = {0x300: 0x60, 0x301: 0xB4, 0x302: 0x5E, 0x303: 0x7E, 0x308: 0xA8, 0x30A: 0xB0, 0x30C: 0x2C7,
           0x327: 0xB8}

# Rows: E (13 keys), D (12), C (12), B (11: the 102nd key first), then ABNT2's key.
LAYOUTS = {
    "us": (
        "` 1 2 3 4 5 6 7 8 9 0 - =   q w e r t y u i o p [ ]   a s d f g h j k l ; ' \\   < z x c v b n m , . /   none",
        "~ ! @ # $ % ^ & * ( ) _ +   Q W E R T Y U I O P { }   A S D F G H J K L : \" |   > Z X C V B N M < > ?   none",
        "",
    ),
    "gb": (
        "` 1 2 3 4 5 6 7 8 9 0 - =   q w e r t y u i o p [ ]   a s d f g h j k l ; ' #   \\ z x c v b n m , . /   none",
        "¬ ! \" £ $ % ^ & * ( ) _ +   Q W E R T Y U I O P { }   A S D F G H J K L : @ ~   | Z X C V B N M < > ?   none",
        "¦ none none none € none none none none none none none none   none none é none none none ú í ó none none none"
        "   á none none none none none none none none none none none   none none none none none none none none none none none   none",
    ),
    "de": (
        "dead_circumflex 1 2 3 4 5 6 7 8 9 0 ß dead_acute   q w e r t z u i o p ü +   a s d f g h j k l ö ä #   < y x c v b n m , . -   none",
        "° ! \" § $ % & / ( ) = ? dead_grave   Q W E R T Z U I O P Ü *   A S D F G H J K L Ö Ä '   > Y X C V B N M ; : _   none",
        "none none ² ³ none none none { [ ] } \\ none   @ none € none none none none none none none none ~"
        "   none none none none none none none none none none none none   | none none none none none none µ none none none   none",
    ),
    "fr": (
        "² & é \" ' ( - è _ ç à ) =   a z e r t y u i o p dead_circumflex $   q s d f g h j k l m ù *   < w x c v b n , ; : !   none",
        "none 1 2 3 4 5 6 7 8 9 0 ° +   A Z E R T Y U I O P dead_diaeresis £   Q S D F G H J K L M % µ   > W X C V B N ? . / §   none",
        "none none ~ # { [ | ` \\ ^ @ ] }   none none € none none none none none none none none ¤"
        "   none none none none none none none none none none none none   none none none none none none none none none none none   none",
    ),
    "es": (
        "º 1 2 3 4 5 6 7 8 9 0 ' ¡   q w e r t y u i o p dead_grave +   a s d f g h j k l ñ dead_acute ç   < z x c v b n m , . -   none",
        "ª ! \" · $ % & / ( ) = ? ¿   Q W E R T Y U I O P dead_circumflex *   A S D F G H J K L Ñ dead_diaeresis Ç   > Z X C V B N M ; : _   none",
        "\\ | @ # ~ € ¬ none none none none none none   none none € none none none none none none none [ ]"
        "   none none none none none none none none none none { }   none none none none none none none none none none none   none",
    ),
    "it": (
        "\\ 1 2 3 4 5 6 7 8 9 0 ' ì   q w e r t y u i o p è +   a s d f g h j k l ò à ù   < z x c v b n m , . -   none",
        "| ! \" £ $ % & / ( ) = ? ^   Q W E R T Y U I O P é *   A S D F G H J K L ç ° §   > Z X C V B N M ; : _   none",
        "none none none none none € none none none none none none none   none none € none none none none none none none [ ]"
        "   none none none none none none none none none @ # none   none none none none none none none none none none none   none",
    ),
    "pt": (
        "\\ 1 2 3 4 5 6 7 8 9 0 ' «   q w e r t y u i o p + dead_acute   a s d f g h j k l ç º dead_tilde   < z x c v b n m , . -   none",
        "| ! \" # $ % & / ( ) = ? »   Q W E R T Y U I O P * dead_grave   A S D F G H J K L Ç ª dead_circumflex   > Z X C V B N M ; : _   none",
        "none none @ £ § € none { [ ] } none none   none none € none none none none none none none dead_diaeresis none"
        "   none none none none none none none none none none none none   none none none none none none none none none none none   none",
    ),
    "br": (
        "' 1 2 3 4 5 6 7 8 9 0 - =   q w e r t y u i o p dead_acute [   a s d f g h j k l ç dead_tilde ]   \\ z x c v b n m , . ;   /",
        "\" ! @ # $ % dead_diaeresis & * ( ) _ +   Q W E R T Y U I O P dead_grave {   A S D F G H J K L Ç dead_circumflex }   | Z X C V B N M < > :   ?",
        "none ¹ ² ³ £ ¢ ¬ none none none none none §   / ? ° none none none none none none none none ª"
        "   none none none none none none none none none none none º   none none none ₢ none none none none none none none   °",
    ),
}


def level(text):
    if not text.strip():
        return [0] * 49
    out = []
    for tok in text.split():
        if tok == "none":
            out.append(0)
        elif tok.startswith("dead_"):
            out.append(DEAD[tok[5:]])
        else:
            assert len(tok) == 1, tok
            out.append(ord(tok))
    assert len(out) == 49, (len(out), text)
    return out


def compositions():
    """(mark, base) -> the one character, for every dead key over Basic Latin letters."""
    out = []
    for mark in sorted(DEAD.values()):
        for base in list(range(0x41, 0x5B)) + list(range(0x61, 0x7B)):
            c = unicodedata.normalize("NFC", chr(base) + chr(mark))
            if len(c) == 1:
                out.append((mark, base, ord(c)))
    return out


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    tables = {name: [level(t) for t in levels] for name, levels in LAYOUTS.items()}
    comp = compositions()

    hexes = lambda row: ", ".join(f"0x{v:X}" for v in row)
    cpp = ["// Generated by tools/embedded/gen_keymap.py. Do not edit: change the table there.", "",
           f"constexpr int kKeySlots = {len(SLOTS)};",
           f"constexpr unsigned char kKeySlotCode[kKeySlots] = {{ {', '.join(str(c) for c in SLOTS)} }};", "",
           "constexpr Keymap kKeymaps[] = {"]
    for name, (plain, shift, altgr) in tables.items():
        cpp += [f'    {{ "{name}",', f"      {{ {hexes(plain)} }},", f"      {{ {hexes(shift)} }},",
                f"      {{ {hexes(altgr)} }} }},"]
    cpp += ["};", "", "// A dead key, then a letter: the one character.",
            "constexpr char32_t kKeyCompose[][3] = {"]
    cpp += [f"    {{ 0x{m:X}, 0x{b:X}, 0x{c:X} }}," for m, b, c in comp]
    cpp += ["};", "", "// What a dead key types alone.", "constexpr char32_t kKeySpacing[][2] = {"]
    cpp += [f"    {{ 0x{m:X}, 0x{s:X} }}," for m, s in sorted(SPACING.items())]
    cpp += ["};", ""]
    path = f"{sys.argv[1]}/dil/embedded/dil_keymap_tables.inc"
    open(path, "w", newline="\n", encoding="utf-8").write("\n".join(cpp))
    print("wrote", path)

    if len(sys.argv) > 2:
        rs = ["//! Generated by DIL's tools/embedded/gen_keymap.py. Do not edit: change the table there.", "",
              f"pub(crate) const SLOT_CODE: [u8; {len(SLOTS)}] = [{', '.join(str(c) for c in SLOTS)}];", "",
              "/// name, then the plain, Shift and AltGr levels",
              "#[allow(clippy::type_complexity)]",
              f"pub(crate) const KEYMAPS: [(&str, [u32; 49], [u32; 49], [u32; 49]); {len(tables)}] = ["]
        for name, (plain, shift, altgr) in tables.items():
            rs += [f'    ("{name}",', f"     [{hexes(plain)}],", f"     [{hexes(shift)}],", f"     [{hexes(altgr)}]),"]
        rs += ["];", "", "/// A dead key, then a letter: the one character.",
               f"pub(crate) const COMPOSE: [(u32, u32, u32); {len(comp)}] = ["]
        rs += [f"    (0x{m:X}, 0x{b:X}, 0x{c:X})," for m, b, c in comp]
        rs += ["];", "", "/// What a dead key types alone.",
               f"pub(crate) const SPACING: [(u32, u32); {len(SPACING)}] = ["]
        rs += [f"    (0x{m:X}, 0x{s:X})," for m, s in sorted(SPACING.items())]
        rs += ["];", ""]
        path = f"{sys.argv[2]}/crates/rdil-host-embedded/src/keymap_tables.rs"
        open(path, "w", newline="\n", encoding="utf-8").write("\n".join(rs))
        print("wrote", path)


if __name__ == "__main__":
    main()
