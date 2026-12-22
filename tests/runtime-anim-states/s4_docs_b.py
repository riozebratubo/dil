#!/usr/bin/env python3
"""v8 stage 4's documentation, continued: the states section no longer says
anchor and parent changes cannot be animated. Applied once; see patch.py.
"""
from patch import edit

edit("dil/README.md", "keeps its place on the screen. Both jump; animating them is v8.4.",
     "keeps its place on the screen. Both jump, unless the transition that runs has an\nAnchorAnimation or a ParentAnimation, below.")
