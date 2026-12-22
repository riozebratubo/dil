import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('tests/runtime-models-views/device_models.py')
p.rep(r'''    ok, got = act("reset", "10010")
    check(ok, "Reset: the book as it started", got)
''', r'''    ok, got = act("reset", "10010")
    check(ok, "Reset: the book as it started", got)

    # The basket: a ListModel its handlers change. Tapping a row removes it
    # from inside the copy that goes away.
    got = basket(d.shot())
    check(got == "AKP", "the basket as its ListElements wrote it", got)
    ok, got = press_basket(400, BASKET0 + BASKET_PITCH, "AP")
    check(ok, "a tapped row takes itself out", got)
    ok, got = press_basket(132, 1998 - BASKET_PITCH, "APF")
    check(ok, "Add figs appends a row", got)
    d.shot().save("build/v9s1-device-basket.png")
''')
p.rep(r'''def name_crop(im, k):''', r'''BASKET0 = 1650
BASKET_PITCH = 110
FRUIT = {"A": (0xe0, 0x5a, 0x5a), "K": (0x5a, 0xe0, 0x7a), "P": (0x9a, 0x5a, 0xe0),
         "F": (0xe0, 0xa0, 0x5a)}


def basket(im):
    """The basket's rows, by the colour of each one's square."""
    out = ""
    for k in range(6):
        px = im.getpixel((100, BASKET0 + BASKET_PITCH * k))
        hit = [n for n, c in FRUIT.items() if d.near(px, c, 30)]
        if not hit:
            break
        out += hit[0]
    return out


def press_basket(x, y, want, tries=4):
    got = ""
    for _ in range(tries):
        d.press(x, y)
        time.sleep(1.2)
        got = basket(d.shot())
        if got == want:
            return True, got
    return False, got


def name_crop(im, k):''')
p.save()
