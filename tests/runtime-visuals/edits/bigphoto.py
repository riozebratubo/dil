import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('tests/runtime-visuals/make-demo-images.py',
'''    photo.jpg   a JPEG, 4:2:0, big enough that sourceSize has something to do
    spin.gif    an animated GIF, eight frames''',
'''    photo.jpg   a JPEG, 4:2:0, big enough that sourceSize has something to do
    big.jpg     a much larger JPEG, enough work that decoding it on the frame
                thread would miss a frame -- what `asynchronous` is for
    spin.gif    an animated GIF, eight frames''')

edit('tests/runtime-visuals/make-demo-images.py',
'''def spin(out_dir):''',
'''def big(out_dir):
    # Large enough that decoding it costs tens of milliseconds -- the point is
    # that it happens on a worker and no frame is late. Smooth over most of its
    # area, with a band of detail, so it stays a sensible size on disk.
    w, h = 1600, 1200
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        fy = y / h
        for x in range(w):
            fx = x / w
            r = int(40 + 180 * fx)
            g = int(60 + 150 * fy)
            b = int(200 - 120 * fx * fy)
            if abs(fy - 0.5) < 0.12:
                # A textured band: detail for the decoder, and something whose
                # position is obvious in a screenshot.
                r = (r + x * 7 + y * 3) % 256
                g = (g + x * 3) % 256
            px[x, y] = (max(0, min(255, r)), max(0, min(255, g)), max(0, min(255, b)))

    d = ImageDraw.Draw(im)
    d.ellipse([w * 0.30, h * 0.22, w * 0.70, h * 0.78], fill=(250, 245, 230))
    d.ellipse([w * 0.42, h * 0.38, w * 0.58, h * 0.62], fill=(30, 40, 70))
    im.save(os.path.join(out_dir, "big.jpg"), quality=80, subsampling=2)


def spin(out_dir):''')

edit('tests/runtime-visuals/make-demo-images.py',
'''    photo(out_dir)
    spin(out_dir)
    panel9(out_dir)
    for name in ("photo.jpg", "spin.gif", "panel9.png"):''',
'''    photo(out_dir)
    big(out_dir)
    spin(out_dir)
    panel9(out_dir)
    for name in ("photo.jpg", "big.jpg", "spin.gif", "panel9.png"):''')

print('ok')
