"""Sets every app manifest's "description" to the app's name and empties "publisher".

Windows shows an exe's FileDescription (from "description") as its name in Task
Manager, so the description is the app name. No org yet, so no publisher.

Edits text in place (keeps each file's layout). Name comes from the file's own
"name", else the sibling Manifest.json's. Run from the repo root:
    python tools/manifests/name-as-description.py [--apply]
"""
import json, os, re, subprocess, sys

apply = "--apply" in sys.argv
files = subprocess.run(["git", "ls-files", "*Manifest*.json"], capture_output=True,
                       text=True, check=True).stdout.split()
# the apps only: test fixtures and probes under tests/ and tools/ are left alone
ROOTS = ("samples/", "dil/debugger/")
files = [f for f in files if f.startswith(ROOTS) and "third_party/" not in f]

# apps whose "name" is lower case: the description is the display form
DISPLAY = {}

desc_re = re.compile(r'("description"\s*:\s*)"((?:[^"\\]|\\.)*)"')
pub_re = re.compile(r'("publisher"\s*:\s*)"((?:[^"\\]|\\.)*)"')

def top_name(path):
    try:
        with open(path, encoding="utf-8") as fh:
            return json.load(fh).get("name")
    except (OSError, ValueError):
        return None

changed = 0
for f in files:
    with open(f, encoding="utf-8", newline="") as fh:
        text = fh.read()
    try:
        doc = json.loads(text)
    except ValueError:
        print(f"SKIP (not JSON): {f}")
        continue
    if not isinstance(doc, dict):
        continue
    new = text
    if "description" in doc:
        name = doc.get("name") or top_name(os.path.join(os.path.dirname(f), "Manifest.json"))
        name = DISPLAY.get(name, name)
        if not name:
            print(f"SKIP description (no name found): {f}")
        else:
            # only the top-level key: a top-level description is the first match
            # in every manifest here; check that holds before trusting it.
            m = desc_re.search(new)
            if m and json.loads('"' + m.group(2) + '"') == doc["description"]:
                if doc["description"] != name:
                    new = new[:m.start()] + m.group(1) + json.dumps(name, ensure_ascii=False) + new[m.end():]
            else:
                print(f"SKIP description (layout): {f}")
    if "publisher" in doc and doc["publisher"] != "":
        m = pub_re.search(new)
        if m:
            new = new[:m.start()] + m.group(1) + '""' + new[m.end():]
    if new != text:
        changed += 1
        after = json.loads(new)
        print(f"{f}: description {doc.get('description')!r} -> {after.get('description')!r}; "
              f"publisher {doc.get('publisher')!r} -> {after.get('publisher')!r}")
        if apply:
            with open(f, "w", encoding="utf-8", newline="") as fh:
                fh.write(new)
print(f"{changed} file(s) {'changed' if apply else 'would change'}")
