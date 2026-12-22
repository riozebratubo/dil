# check_keyword_table.py -- fix round 2026-10-20, area lsp (finding L-2).
#
# dilc --lsp reads an app's dil_app() call to know how the build checks its
# files. It ends a keyword's value list at any `^[A-Z][A-Z_0-9]+$` word, as
# dil/cmake's argument splitters do, and keeps two small tables
# (kValuedKeywords, kFlagKeywords in dil/compiler/dil_lsp.cpp) for the keywords
# whose words it uses. This test keeps both in step with the build:
#
#   1. every keyword the build takes -- the cmake_parse_arguments() lists of
#      dil/CMakeLists.txt and dil/cmake/*.cmake, and the words the dil/cmake
#      splitters compare with `STREQUAL "X"` -- is caught by that rule;
#   2. every name in the two tables is a keyword the build takes;
#   3. the keywords whose values change what `dilc --check` accepts are in
#      kValuedKeywords (the list below is the build's: what dil_add_ui(),
#      dil_add_queries() and the .nav step turn into dilc arguments).
#
#   python -I tests/regress/compiler-1019/lsp/fix/check_keyword_table.py
import glob
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", "..", ".."))
RULE = re.compile(r"^[A-Z][A-Z_0-9]+$")

# The dil_app() keywords whose values become dilc --check arguments.
MUST_READ = {"STYLE", "COLORS", "FONT_SIZES", "MAX_LAYOUT_PASSES", "REQUEST_NAMESPACE", "QUERY_NAMESPACE",
             "NAMESPACE", "REQUESTS", "QUERIES", "DIL", "ROUTES", "SQLITE", "LINKS", "DYNAMIC"}
MUST_FLAG = {"REGEX", "AUDIO", "LINKS", "SHARE_IN", "DYNAMIC", "ACCESSIBILITY", "IMAGE_WEBP", "IMAGE_AVIF",
             "IMAGE_HEIC", "LINT"}


def cmake_keywords():
    words = set()
    files = [os.path.join(ROOT, "dil", "CMakeLists.txt")] + sorted(glob.glob(os.path.join(ROOT, "dil", "cmake", "*.cmake")))
    for f in files:
        text = open(f, encoding="utf-8").read()
        # cmake_parse_arguments(ARG "<flags>" "<single>" "<multi>" ${ARGN})
        for m in re.finditer(r"cmake_parse_arguments\(\s*\w+((?:\s+\"[^\"]*\")+)", text):
            for lst in re.findall(r"\"([^\"]*)\"", m.group(1)):
                words.update(w for w in lst.split(";") if w)
        # the splitters: if(_a STREQUAL "AUDIO") ...
        for m in re.finditer(r"_a\s+STREQUAL\s+\"([A-Z][A-Z_0-9]*)\"", text):
            words.add(m.group(1))
    return words


def lsp_table(name):
    src = open(os.path.join(ROOT, "dil", "compiler", "dil_lsp.cpp"), encoding="utf-8").read()
    m = re.search(r"const char\* const " + name + r"\[\]\s*=\s*\{([^}]*)\}", src)
    if not m:
        return None
    return set(re.findall(r"\"([^\"]+)\"", m.group(1)))


def main():
    fails = []
    kws = cmake_keywords()
    if len(kws) < 30:
        fails.append("found only %d build keywords: the parser of this test is out of date" % len(kws))
    bad = sorted(w for w in kws if not RULE.match(w))
    if bad:
        fails.append("build keywords the server's rule would take as values: %r" % bad)
    valued = lsp_table("kValuedKeywords")
    flags = lsp_table("kFlagKeywords")
    if valued is None or flags is None:
        fails.append("kValuedKeywords / kFlagKeywords not found in dil_lsp.cpp")
    else:
        stale = sorted((valued | flags) - kws)
        if stale:
            fails.append("names in the server's tables the build does not take: %r" % stale)
        missing = sorted(MUST_READ - valued)
        if missing:
            fails.append("keywords whose values the check needs, missing from kValuedKeywords: %r" % missing)
        missing = sorted(MUST_FLAG - flags)
        if missing:
            fails.append("flags the check needs, missing from kFlagKeywords: %r" % missing)
        not_build = sorted((MUST_READ | MUST_FLAG) - kws)
        if not_build:
            fails.append("this test names keywords the build no longer takes: %r" % not_build)
    print("build keywords: %d; server tables: %d valued, %d flags" % (len(kws), len(valued or ()), len(flags or ())))
    for f in fails:
        print("FAIL " + f)
    if not fails:
        print("PASS keyword table in step with dil/CMakeLists.txt and dil/cmake/*.cmake")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
