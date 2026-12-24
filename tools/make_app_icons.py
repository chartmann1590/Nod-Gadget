"""Makes the icons of the Google Play app and its store page. Needs Pillow.

The gadget's own face, not Nod's character: that belongs to n8n.
"""
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
RES = ROOT / 'app/android/app/src/main/res'
PINK, INK, WHITE = (244, 114, 182, 255), (11, 11, 16, 255), (244, 242, 234, 255)


def icon(size, part, back):
    """A face with a pink ring; [part] is how much of the picture it fills."""
    big = 1024
    out = Image.new('RGBA', (big, big), back)
    draw = ImageDraw.Draw(out)
    r = big * part / 2
    c = big / 2
    draw.ellipse((c - r, c - r, c + r, c + r), fill=PINK)
    draw.ellipse((c - r * .8, c - r * .8, c + r * .8, c + r * .8), fill=INK)
    for x in (-.27, .27):
        draw.rounded_rectangle((c + (x - .12) * r, c - .27 * r, c + (x + .12) * r, c + .27 * r), r * .12, fill=WHITE)
    return out.resize((size, size), Image.LANCZOS)


for name, dp in dict(mdpi=1, hdpi=1.5, xhdpi=2, xxhdpi=3, xxxhdpi=4).items():
    folder = RES / f'mipmap-{name}'
    icon(int(48 * dp), .8, INK).save(folder / 'ic_launcher.png')
    # Android shows the middle 66 of these 108 dp for certain.
    icon(int(108 * dp), .56, (0, 0, 0, 0)).save(folder / 'ic_launcher_foreground.png')
store = ROOT / 'play/store'
store.mkdir(parents=True, exist_ok=True)
icon(512, .8, INK).save(store / 'icon.png')
