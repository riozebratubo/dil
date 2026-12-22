# v11 stage 4: the demo's "fps" becomes "frames": how many frames the app has
# drawn, counted by the host. It stands still while the screen does, which is
# what render-on-demand should look like.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:60])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

patch('src/app_state.h', [
    ("// `bind \"app::state.fps\"` reads the field below.",
     "// `bind \"app::state.frames\"` reads the field below."),
    ("    int fps = 0;\n",
     "    // Frames the host has drawn. v11 stage 4 made the host draw only when\n"
     "    // something changes, so this stands still while the screen does -- and\n"
     "    // a screen reads it without waking anything up.\n"
     "    int frames = 0;\n"),
])

s = open('ui/main_screen.dil', encoding='utf-8').read()
old_prop = [l for l in s.split('\n') if 'bind "app::state.fps"' in l]
assert len(old_prop) == 1, old_prop
line = old_prop[0]
new_line = line.replace('fps:   0', 'frames: 0').replace('app::state.fps', 'app::state.frames')
assert new_line != line
s = s.replace(line, new_line, 1)
a = '"{plural(taps)}  |  {fps} fps"'
assert s.count(a) == 1
s = s.replace(a, '"{plural(taps)}  |  {frames} frames"', 1)
a = "Reads `taps` and `fps`"
assert s.count(a) == 1
s = s.replace(a, "Reads `taps` and `frames`", 1)
open('ui/main_screen.dil', 'w', encoding='utf-8').write(s)
print('ok')
