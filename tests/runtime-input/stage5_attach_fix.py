# v6 stage 5: a validator is attached to its TextInput, not attached as a scroll
# bar is -- the constructor gave it .attach_to() too. And the case runner called a
# clang run that failed silently "clean".
#
#   python tests/runtime-input/stage5_attach_fix.py
from patchlib import patch

patch('dil/compiler/dil_emit.cpp', [
    ("        // A scroll bar goes on the Flickable or the ScrollView it belongs to.\n"
     "        for (const Element* e : info.elements)\n"
     "            if (!e->attached_as.empty() && !e->owning_repeat && e->parent)\n",
     "        // A scroll bar goes on the Flickable or the ScrollView it belongs to. A\n"
     "        // validator is wired by anchor_wiring() instead.\n"
     "        for (const Element* e : info.elements)\n"
     "            if (!e->attached_as.empty() && e->attached_as != \"validator\" &&\n"
     "                !e->owning_repeat && e->parent)\n"),
])

patch('tests/runtime-input/cases.ps1', [
    ("            $note = if ($r[1]) { $r[1] } else { 'generated C++ is clean under clang -Wall -Wextra' }\n",
     "            $note = if ($r[1]) { $r[1] }\n"
     "                    elseif (-not $r[0]) { \"clang failed without a word; run it by hand on $cpp\" }\n"
     "                    else { 'generated C++ is clean under clang -Wall -Wextra' }\n"),
])
