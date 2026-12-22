#!/usr/bin/env python3
"""v8 stage 3: a State and what it holds are not attached to anything at run time."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

edit("dil/compiler/dil_emit.cpp", '''           at == "shaderEffect" || at == "animation" || at == "behavior";''',
'''           at == "shaderEffect" || at == "animation" || at == "behavior" ||
           at == "states" || at == "stateItem";''')

C = "tests/runtime-anim-states/make_s3_cases.py"
edit(C, '''            PropertyChanges { target: card; level: 0.5; tone: "#20a060" }''',
'''            PropertyChanges { target: card; level: 0.5; tone: "#20a060" }
            PropertyChanges { target: tag; visible: false }''')
edit(C, '''                PropertyAction { target: band; property: "visible" }''',
'''                PropertyAction { target: tag; property: "visible" }''')
