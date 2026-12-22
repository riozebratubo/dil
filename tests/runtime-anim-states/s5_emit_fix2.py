#!/usr/bin/env python3
"""v8 stage 5, emitter: what a timer's handler writes during tick() is
recomputed in the same frame, as a scroll position read after tick() already
is, so a screen with a clock wakes once a tick rather than twice. Applied once;
see patch.py.
"""
from patch import edit

edit("dil/compiler/dil_emit.cpp", r'''             "    if (dil_poll_scroll_())\n"
             "        update(c);   // bindings that read a scroll position, this frame\n"''',
     r'''             "    bool again_ = dil_poll_scroll_();   // bindings that read a scroll position\n"
             "    if (dil_pending_())\n"
             "        again_ = true;   // and what a timer's handler wrote, this frame\n"
             "    if (again_)\n"
             "        update(c);\n"''')
