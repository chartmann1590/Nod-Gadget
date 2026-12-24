"""Makes the phone app's icons from the Nod avatar. Needs Pillow."""
import json
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
RES = ROOT / 'app/android/app/src/main/res'
IOS = ROOT / 'app/ios/Runner/Assets.xcassets/AppIcon.appiconset'
face = Image.open(ROOT / 'avatars/source/nod-character.png').convert('RGBA')
face = face.crop(face.getchannel('A').getbbox())
BACK = (249, 184, 218)


def icon(size, part, back):
    out = Image.new('RGBA', (size, size), back)
    scale = size * part / max(face.size)
    f = face.resize((round(face.width * scale), round(face.height * scale)), Image.LANCZOS)
    out.alpha_composite(f, ((size - f.width) // 2, (size - f.height) // 2))
    return out


for name, dp in dict(mdpi=1, hdpi=1.5, xhdpi=2, xxhdpi=3, xxxhdpi=4).items():
    folder = RES / f'mipmap-{name}'
    icon(int(48 * dp), .8, BACK + (255,)).save(folder / 'ic_launcher.png')
    # Android shows the middle 66 of these 108 dp for certain.
    icon(int(108 * dp), .56, (0, 0, 0, 0)).save(folder / 'ic_launcher_foreground.png')
folder = RES / 'mipmap-anydpi-v26'
folder.mkdir(exist_ok=True)
(folder / 'ic_launcher.xml').write_text('''<?xml version="1.0" encoding="utf-8"?>
<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
    <background android:drawable="@color/icon_background" />
    <foreground android:drawable="@mipmap/ic_launcher_foreground" />
</adaptive-icon>
''')
(RES / 'values/colors.xml').write_text('''<?xml version="1.0" encoding="utf-8"?>
<resources>
    <color name="icon_background">#%02X%02X%02X</color>
</resources>
''' % BACK)
for i in json.loads((IOS / 'Contents.json').read_text())['images']:
    size = round(float(i['size'].split('x')[0]) * int(i['scale'][0]))
    icon(size, .78, BACK + (255,)).convert('RGB').save(IOS / i['filename'])
