#!/usr/bin/env python3
"""v8 stage 2, demo: the spring ball rests at x 30, so its undershoot on the way
back (about 14 dp) stays inside the page instead of being clipped by it."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

edit("ui/main_screen.dil", '''                        id: springBall
                        x: root.springOn ? 250 : 10''', '''                        id: springBall
                        x: root.springOn ? 250 : 30''')
edit("tests/runtime-anim-states/measure_spring.py", '''def spring(steps, cur=10.0, to=250.0, k=2.0, damping=0.2, eps=0.25):''',
     '''def spring(steps, cur=30.0, to=250.0, k=2.0, damping=0.2, eps=0.25):''')
edit("tests/runtime-anim-states/measure_spring.py", '''`springOn` flips half a second in, and the ball's x -- `springOn ? 250 : 10`''',
     '''`springOn` flips half a second in, and the ball's x -- `springOn ? 250 : 30`''')
edit("tests/runtime-anim-states/measure_spring.py", '''0.25 } }` -- springs from 10 to 250 dp.''', '''0.25 } }` -- springs from 30 to 250 dp.''')
edit("tests/runtime-anim-states/device_spring_video.py", '''    target = 250.0 if abs(start_x - 10.0) < 1.0 else 10.0''', '''    target = 250.0 if abs(start_x - 30.0) < 1.0 else 30.0''')
edit("tests/runtime-anim-states/device_spring.py", '''    target = 250.0 if abs(start - 10.0) < 1.0 else 10.0''', '''    target = 250.0 if abs(start - 30.0) < 1.0 else 30.0''')
edit("tests/runtime-anim-states/device_spring.py", '''    beyond = [x for _, x in xs if (x > 250.5 if target == 250 else x < 9.5)]''', '''    beyond = [x for _, x in xs if (x > 250.5 if target == 250 else x < 29.5)]''')
