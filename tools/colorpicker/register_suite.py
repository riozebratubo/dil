"""One-off (2026-11-18): puts tests/controls-pick/color-picker into the material
probes bundle and notes it in tests/dil-test.ps1, next to dial-angles. Keeps CRLF.
Run from the repo root.
"""
from pathlib import Path


def insert_after(path, anchor, text):
    p = Path(path)
    b = p.read_bytes().decode("utf-8")
    if text in b:
        print(path, "already has it")
        return
    assert anchor in b, path
    p.write_bytes(b.replace(anchor, anchor + text, 1).encode("utf-8"))
    print(path, "ok")


insert_after(
    "tests/regress/probes-material-bundle.ps1",
    "    '..\\controls-pick|dial-angles-probe.dil|dial_angles_probe_dtest.cpp',\r\n",
    "    # ColorPicker, ColorPickerPalette -- the inline picker, the swatch presets, taps,\r\n"
    "    # arrow keys, the custom swatch, and the ColorDialog built on the picker (2026-11-18).\r\n"
    "    '..\\controls-pick|color-picker-probe.dil|color_picker_probe_dtest.cpp',\r\n")
insert_after(
    "tests/dil-test.ps1",
    "    # tests\\controls-pick\\dial-angles-dtest.ps1 -- in tests\\regress\\probes-material-bundle.ps1's one exe\r\n",
    "    # ...and ColorPicker / ColorPickerPalette pick, wrap and take keys (2026-11-18).\r\n"
    "    # tests\\controls-pick\\color-picker-dtest.ps1 -- in tests\\regress\\probes-material-bundle.ps1's one exe\r\n")
