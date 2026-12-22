r"""Writes tests/harness/parallel/dil-test-probe.ps1: a copy of tests/dil-test.ps1
whose script-suite list is fail-probe.ps1 plus harness-selftest, for checking the
failure output and the -Verbose re-run without a real failing suite.

    python tests/harness/parallel/make-probe-runner.py
    powershell -File tests\harness\parallel\dil-test-probe.ps1 -Suites dil\test\selftest [-Verbose]
"""
import pathlib
import re

here = pathlib.Path(__file__).resolve().parent
root = here.parents[2]
text = (root / 'tests' / 'dil-test.ps1').read_text(encoding='utf-8')

text = text.replace('$root = Split-Path -Parent $PSScriptRoot', f"$root = '{root}'", 1)
text = text.replace("(Join-Path $PSScriptRoot 'harness\\cmake-suite.ps1')",
                    "(Join-Path $root 'tests\\harness\\cmake-suite.ps1')", 1)
start = text.index('$ScriptSuites = @(')
end = text.index(')', text.index("pin-leak-test.ps1")) + 1
text = (text[:start] + "$ScriptSuites = @(\n    'tests\\harness\\parallel\\fail-probe.ps1',\n"
        "    'dil\\test\\proof\\harness-selftest.ps1'\n)" + text[end:])
assert "$root = '" in text and "tests\\harness\\cmake-suite.ps1" in text
(here / 'dil-test-probe.ps1').write_text(text, encoding='utf-8')
print('wrote', here / 'dil-test-probe.ps1')
