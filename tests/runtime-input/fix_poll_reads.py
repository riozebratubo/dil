# A binding that reads nothing but a polled value -- `color: enabled ? a : b`,
# `Drag.active: drag.active` -- read as a constant: reads() knew about the four
# read sets that existed before v6 and not about the two v6 added, so the
# binding was folded into the constructor and never recomputed.
#
#   python tests/runtime-input/fix_poll_reads.py
from patchlib import patch

patch('dil/compiler/dil_sema.cpp', [
    ("    static bool reads(const Slot& s)\n"
     "    {\n"
     "        return !s.deps.empty() || !s.geo_reads.empty() ||\n"
     "               !s.prop_reads.empty() || !s.implicit_reads.empty();\n"
     "    }\n",
     "    // Whether anything at all was read: a slot that reads nothing is a constant\n"
     "    // the constructor writes once. Every read set counts, the polled ones\n"
     "    // included -- their slots are made later, but a binding that reads one is\n"
     "    // recomputed whenever a finger changes it.\n"
     "    static bool reads(const Slot& s)\n"
     "    {\n"
     "        return !s.deps.empty() || !s.geo_reads.empty() ||\n"
     "               !s.prop_reads.empty() || !s.implicit_reads.empty() ||\n"
     "               !s.enabled_reads.empty() || !s.poll_reads.empty();\n"
     "    }\n"),
])
