"""Insert the DatePicker theme tokens into each style's theme.dil (2026-11-23).

    python tools/date-picker/add_tokens.py

Inserted after each theme's timePickerNumberFontSize line; a theme that
already has datePickerCellSize is left alone, so it can be run again.
"""
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2] / "dil" / "controls"

ANCHOR = "property real  timePickerNumberFontSize:"
MARKER = "datePickerCellSize:"


def block(cell, font, head, circle, radius, range_color):
    return f"""
    // DatePicker / DatePickerDialog (date_picker.dil): a day's square, the
    // day's text, the large date over the dialog; `datePickerCircle` marks a
    // day with a disc (else a rounded box `datePickerCellRadius` round).
    property real  datePickerCellSize:          {cell}
    property real  datePickerFontSize:          {font}
    property real  datePickerHeadlineFontSize:  {head}
    property bool  datePickerCircle:            {circle}
    property real  datePickerCellRadius:        {radius}
    property color datePickerSelectedColor:     accent
    property color datePickerOnSelectedColor:   onAccent
    property color datePickerTodayColor:        accent
    property color datePickerDayColor:          onSurface
    property color datePickerOtherMonthColor:   Dil.alpha(onSurfaceVariant, 0.7)
    property color datePickerDisabledColor:     Dil.alpha(onSurface, 0.38)
    property color datePickerWeekdayColor:      onSurfaceVariant
    property color datePickerHeaderColor:       onSurface
    property color datePickerRangeColor:        {range_color}
    property color datePickerOnRangeColor:      onSurface
    property color datePickerErrorColor:        error
"""


BLOCKS = {
    "material":    block(40, 14, 28, "true", 20, "Dil.alpha(accent, 0.18)"),
    "materialyou": block(40, 14, 32, "true", 20, "secondaryContainer"),
    "material2":  block(40, 14, 28, "true", 20, "Dil.alpha(accent, 0.18)"),
    "fluent":      block(40, 14, 24, "false", 4, "Dil.alpha(accent, 0.16)"),
    "cupertino":   block(44, 17, 28, "true", 22, "Dil.alpha(accent, 0.16)"),
    "simple":      block(40, 14, 26, "true", 20, "Dil.alpha(accent, 0.18)"),
}


def main():
    for style, text in BLOCKS.items():
        p = ROOT / style / "theme.dil"
        src = p.read_text(encoding="utf-8")
        if MARKER in src:
            print(f"{style}: already there")
            continue
        lines = src.split("\n")
        at = next(i for i, l in enumerate(lines) if ANCHOR in l)
        lines[at + 1:at + 1] = text.rstrip("\n").split("\n")
        p.write_text("\n".join(lines), encoding="utf-8")
        print(f"{style}: added after line {at + 1}")


if __name__ == "__main__":
    main()
