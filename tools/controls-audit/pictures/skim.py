# Several sheets at once, scaled down, to skim: a and b of each page side by side.
#     python tools/controls-audit/pictures/skim.py <out-name> <scale> <page-mode> [<page-mode> ...]
# Writes build/controls-audit-shots/crops/skim-<out-name>.png
import os, sys
from PIL import Image
ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
SHOTS = os.environ.get('DIL_AUDIT_SHOTS') or os.path.join(ROOT, 'build', 'controls-audit-shots')
out, scale, pages = sys.argv[1], float(sys.argv[2]), sys.argv[3:]
rows = []
for p in pages:
    ims = [Image.open(os.path.join(SHOTS, 'sheets', f'{p}-{t}.png')).convert('RGB') for t in 'ab']
    row = Image.new('RGB', (ims[0].width + ims[1].width + 8, max(i.height for i in ims)), '#ff00ff')
    row.paste(ims[0], (0, 0)); row.paste(ims[1], (ims[0].width + 8, 0))
    rows.append(row.resize((int(row.width * scale), int(row.height * scale)), Image.LANCZOS))
sheet = Image.new('RGB', (max(r.width for r in rows), sum(r.height for r in rows)), '#ff00ff')
y = 0
for r in rows:
    sheet.paste(r, (0, y)); y += r.height
os.makedirs(os.path.join(SHOTS, 'crops'), exist_ok=True)
path = os.path.join(SHOTS, 'crops', f'skim-{out}.png')
sheet.save(path); print(path, sheet.size)
