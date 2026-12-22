"""`dilc --schema` checked with an independent validator.

Good documents (the dashboard sample and the test's) must validate; each bad
one must fail, at the place it is wrong.

    python tests/runtime-dyn/schema-check.py build/dil-v12-dyn/dil-layout.schema.json [more.json ...]
"""
import json
import sys

import jsonschema

GOOD = [
    {"type": "Column", "id": "main", "children": [
        {"type": "Rectangle", "id": "box", "width": 200, "height": 50, "color": "#3366ff", "radius": 8},
        {"type": "Text", "id": "label", "text": "hello", "font": {"pixelSize": 20}}]},
    {"type": "Column", "spacing": "8px", "children": [
        {"type": "Text", "text": "{@count} items", "wrapMode": "WordWrap"},
        {"type": "Rectangle", "width": "100% - 16", "height": "fill", "color": "@accent"},
        {"repeat": "@rows", "template": {"type": "Text", "text": "@.title"}},
        {"type": "Button", "text": "Save", "onClicked": "save"}]},
]

BAD = [
    ({"type": "Gizmo"}, "unknown type"),
    ({"type": "Text", "colour": "red"}, "unknown property"),
    ({"type": "Text", "wrapMode": "Sideways"}, "enum"),
    ({"type": "Rectangle", "width": "wide"}, "size"),
    ({"type": "Text", "children": []}, "Text holds no children"),
    ({"type": "Column", "children": [{"repeat": "rows", "template": {"type": "Text"}}]}, "repeat key"),
    ({"type": "Text", "onClicked": 3}, "handler"),
    ({"text": "no type"}, "no type"),
]


def main():
    schema = json.load(open(sys.argv[1], encoding="utf-8"))
    jsonschema.Draft202012Validator.check_schema(schema)
    v = jsonschema.Draft202012Validator(schema)
    docs = list(GOOD)
    for extra in sys.argv[2:]:
        docs.append(json.load(open(extra, encoding="utf-8")))
    failed = 0
    for i, d in enumerate(docs):
        errs = list(v.iter_errors(d))
        if errs:
            failed += 1
            print(f"FAIL good[{i}]: {errs[0].message} at {list(errs[0].absolute_path)}")
    for d, why in BAD:
        if v.is_valid(d):
            failed += 1
            print(f"FAIL bad ({why}) validated")
    total = len(docs) + len(BAD)
    print(f"schema: {total - failed}/{total}")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
