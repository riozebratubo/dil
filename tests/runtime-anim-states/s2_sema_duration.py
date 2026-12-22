#!/usr/bin/env python3
"""v8 stage 2: a Behavior's plain animation may write its duration with a unit."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

edit("dil/compiler/dil_sema.cpp", '''            if (a.name == "duration")
            {
                if (!literal_number(v, n) || n < 0.0)
                    return false;
                d.ms = v.unit == Unit::Sec ? n * 1000.0 : n;
            }''', '''            if (a.name == "duration")
            {
                const bool unit = v.unit == Unit::None || v.unit == Unit::Ms || v.unit == Unit::Sec;
                if (v.kind != ExprKind::Number || !unit || v.num < 0.0)
                    return false;
                d.ms = v.unit == Unit::Sec ? v.num * 1000.0 : v.num;
            }''')
