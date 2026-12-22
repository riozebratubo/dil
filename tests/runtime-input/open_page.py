# Gets the test device onto one of the DIL demo's pages, from wherever it is.
#
#   python tests/runtime-input/open_page.py [page]     page 0..3, default 3 ("v6 input")
#
# The app opens on its ImGui gallery; "Open DIL screen" switches to DIL, and the
# header's buttons switch pages. MIUI drops some injected presses, so each step
# is repeated until a pixel shows it took. Coordinates are <serial>'s screen
# pixels (1080 x 2400).
import subprocess
import sys
import time

sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
import device  # noqa: E402  (tests/runtime-input/device.py)

PURPLE = (0x7a, 0x5a, 0xf0)

# Far right on the "Open DIL screen" row: the button's blue on the gallery, the
# DIL screen's background there otherwise. The left end of the row will not do --
# the DIL screen's grey band sits there, close enough to the button's blue to pass
# a loose comparison.
DIL_BACKGROUND = (0x0f, 0x0f, 0x12)
GALLERY_PROBE = (900, 274)

# The page buttons' left ends, clear of their labels.
PAGE_X = [60, 250, 532, 760]
PAGE_Y = 401


def pixel(x, y):
    from PIL import Image
    import io
    data = device.adb('exec-out', 'screencap', '-p').stdout
    return Image.open(io.BytesIO(data)).convert('RGB').getpixel((x, y))


def near(a, b, tol=24):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


def on_gallery():
    return not near(pixel(*GALLERY_PROBE), DIL_BACKGROUND, 6)


def main(argv):
    page = int(argv[0]) if argv else 3
    device.require_front()

    for attempt in range(6):
        if not on_gallery():
            break
        device.adb('shell', 'input', 'swipe', '504', '274', '504', '274', '200')
        time.sleep(1.5)
    else:
        print('still on the gallery after 6 presses')
        return 1

    for attempt in range(6):
        if near(pixel(PAGE_X[page], PAGE_Y), PURPLE):
            print('on page %d' % page)
            return 0
        x = PAGE_X[page] + 60
        device.adb('shell', 'input', 'swipe', str(x), str(PAGE_Y), str(x), str(PAGE_Y), '200')
        time.sleep(1.5)
    print('could not reach page %d' % page)
    return 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
