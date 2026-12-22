"""The OCR probe's picture (samples/ocrprobe/pictures/line.png): one line of dark text on white,
drawn with a font the machine has. Run again to change it; the probe reads whatever is there."""
import sys
from PIL import Image, ImageDraw, ImageFont

out = sys.argv[1] if len(sys.argv) > 1 else 'samples/ocrprobe/pictures/line.png'
text = 'Tesseract reads this line 2026'
font = None
for name in ('arial.ttf', 'DejaVuSans.ttf', 'Helvetica.ttc'):
    try:
        font = ImageFont.truetype(name, 40)
        break
    except OSError:
        pass
font = font or ImageFont.load_default()
img = Image.new('RGB', (720, 90), 'white')
ImageDraw.Draw(img).text((20, 20), text, fill=(20, 20, 20), font=font)
img.save(out)
print(out)
