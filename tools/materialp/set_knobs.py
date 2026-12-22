"""Sets Theme properties in dil/controls/materialp/theme.dil by name (rdil's copy follows
with rdil's tools/materialp/sync_from_dil.py).

    python tools/materialp/set_knobs.py "name=value" ["name=value" ...]

Each name must be declared exactly once (`property <type> name: value`). The
value replaces everything after the colon up to the end of the line, so a
trailing comment on that line goes too.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
THEME = ROOT / "dil/controls/materialp/theme.dil"


def main():
    s = THEME.read_text(encoding="utf-8")
    for arg in sys.argv[1:]:
        name, value = arg.split("=", 1)
        pat = re.compile(r"^(\s*property\s+\w+\s+" + re.escape(name) + r":\s*)(.*)$", re.M)
        found = pat.findall(s)
        if len(found) != 1:
            raise SystemExit(f"{name}: found {len(found)} times")
        s = pat.sub(lambda m: m.group(1) + value, s)
        print(f"{name}: {found[0][1].strip()}  ->  {value}")
    THEME.write_text(s, encoding="utf-8", newline="")


if __name__ == "__main__":
    main()
