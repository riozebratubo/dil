# docs/GRAPHICS.md: turns a dil-preview --shot BMP into the PNG the guide
# embeds, cropped to a box in the shot's own pixels.
#
#   python bmp2png.py <in.bmp> <out.png> [x0,y0,x1,y1]
#
# Mind what a shot is: the device's screen at the zoom the window allowed
# (`--zoom 0.5` falls back to 0.371 when the window cannot fit it; the preview
# prints "scale <s> px/dp"), with the simulated status bar on top -- layout dp
# start below that inset. `--tap x,y` takes *device* pixels, inset included:
# a point at (x, y) dp is (x * 2.8125, 125 + y * 2.8125) on the default moto g86.
import sys
from PIL import Image


def main():
    src, dst = sys.argv[1], sys.argv[2]
    im = Image.open(src).convert('RGB')
    if len(sys.argv) > 3 and sys.argv[3]:
        box = tuple(int(v) for v in sys.argv[3].split(','))
        box = (max(0, box[0]), max(0, box[1]), min(im.width, box[2]), min(im.height, box[3]))
        im = im.crop(box)
    im.save(dst, optimize=True)
    print(dst, im.size)


if __name__ == '__main__':
    main()
