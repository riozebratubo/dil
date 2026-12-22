import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('tests/runtime-models-views/device_blocks.py')
p.rep(r'''    # The beats: the second button in the row; their label is below the card.
    im = d.shot()
    beats = find_button(im, by, by + 80, bx + 240)
    check(beats is not None, "the Beats button")
    if beats is None:
        return 1
    label = (40, card_y + 150, 600, card_y + 230)
    before = im.crop(label).tobytes()
    started = False
    for _ in range(4):
        d.press(beats[0] + 60, beats[1] + 10)
        time.sleep(2.0)
        a = d.shot().crop(label).tobytes()
        time.sleep(1.0)
        b = d.shot().crop(label).tobytes()
        if a != before and a != b:
            started = True
            break
    check(started, "Beats: the Instantiator's timers count while nobody holds them")
    d.shot().save("build/v9s2-device-beats.png")
''', r'''    # The beats: the second button in the row; their label is below the card,
    # which the longer card has pushed off the end, so scroll there again.
    for _ in range(2):
        swipe_up()
        time.sleep(0.8)
    time.sleep(1.0)
    im = d.shot()
    rows = dot_rows(im)
    below = max(v[0] for v in rows.values()) + 40
    bx, by = find_button(im, below, im.size[1] - 250)
    y = by + 150
    while y < im.size[1] - 1 and d.near(im.getpixel((200, y)), LONG_CARD, 12):
        y += 2
    label = (40, y + 10, 600, y + 100)
    beats = find_button(im, by, by + 80, bx + 240)
    check(beats is not None, "the Beats button")
    if beats is None:
        return 1

    def right_edge(img):
        x = beats[0]
        while x < img.size[0] - 1 and d.near(img.getpixel((x, beats[1] + 10)), PURPLE, 20):
            x += 1
        return x

    narrow = right_edge(im)
    toggled = False
    for _ in range(4):
        d.press(beats[0] + 40, beats[1] + 10)
        time.sleep(1.5)
        if right_edge(d.shot()) > narrow + 20:   # "Stop beats" is wider than "Beats"
            toggled = True
            break
    check(toggled, "Beats pressed: the button now reads Stop beats")
    a = d.shot().crop(label).tobytes()
    time.sleep(1.5)
    b = d.shot().crop(label).tobytes()
    check(a != b, "the Instantiator's timers count while nobody holds them")
    d.shot().save("build/v9s2-device-beats.png")
''')
p.save()
print('ok')
