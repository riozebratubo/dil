#!/usr/bin/env python3
"""Writes v8 stage 3's later cases into tests/runtime-anim-states/cases/: what the demo found.

    python tests/runtime-anim-states/make_s3_cases_b.py
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))

CASES = {
"ok_stategroup_native.dil": '''// expect: ok
// A native function beside a StateGroup with an id: the references a native
// body gets skip the group and its states, which have no member.
StateGroupNative : Item {
    id: root
    property int taps: 0

    function poke(amount: int) native {
        self.set_taps(self.taps() + amount);
        box.radius = 2.0f * c.scale;
    }

    StateGroup {
        id: shelf
        states: [
            State { id: onState; name: "on"; PropertyChanges { target: box; opacity: 0.5 } }
        ]
        transitions: [
            Transition { id: fade; NumberAnimation { id: fadeAnim; properties: "opacity"; duration: 200 } }
        ]
    }

    Rectangle {
        id: box
        width: 10
        height: 10
        onClicked: { poke(1); shelf.state = "on" }
    }
}
''',
}

for name, text in CASES.items():
    with open(os.path.join(HERE, "cases", name), "w", newline="\n") as f:
        f.write(text)
    print("wrote", name)
