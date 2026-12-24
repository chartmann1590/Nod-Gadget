"""Draws the pictures of the tutorials: python tools/tutorial_art.py OUT [name ...]

They use the website's colours and fonts. Needs Pillow, and Chrome to draw them
(set CHROME if it is not in the usual place). OUT is web/assets/tutorials for the
website; the app on the "play" branch has copies in app/assets/guide.
"""
import os, subprocess, sys, tempfile
from html import escape
from pathlib import Path

from PIL import Image

ASSETS = Path(__file__).parent.parent / 'web/assets'
CHROME = os.environ.get('CHROME', r'C:\Program Files\Google\Chrome\Application\chrome.exe')
PINK, INK, RAISED, LINE, TEXT, SOFT, PLUM = '#f472b6', '#0b0b10', '#181820', '#2c2b38', '#f4f2ea', '#b0adbd', '#2a0617'
W, H = 1200, 675


def t(x, y, s, size=30, fill=TEXT, weight=500, anchor='middle', font='Figtree', more=''):
    return f'<text x="{x}" y="{y}" font-size="{size}" fill="{fill}" font-weight="{weight}" text-anchor="{anchor}" font-family="{font}" {more}>{escape(s)}</text>'


def title(x, y, s, size=34, **k):
    return t(x, y, s, size, weight=600, font='Unbounded', more='letter-spacing="-.02em"', **k)


def box(x, y, w, h, r=24, fill=RAISED, stroke=LINE, width=2):
    return f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{fill}" stroke="{stroke}" stroke-width="{width}"/>'


def line(d, stroke=PINK, width=6, dash=''):
    return f'<path d="{d}" fill="none" stroke="{stroke}" stroke-width="{width}" stroke-linecap="round" stroke-linejoin="round" {f"stroke-dasharray={chr(34)}{dash}{chr(34)}" if dash else ""}/>'


def dot(x, y, r, fill=PINK):
    return f'<circle cx="{x}" cy="{y}" r="{r}" fill="{fill}"/>'


def pill(x, y, w, h, s, fill=PINK, color=PLUM, size=28):
    return box(x, y, w, h, h / 2, fill, 'none', 0) + t(x + w / 2, y + h / 2 + size * .35, s, size, color, 600)


def eyes(x, y, s=1.0, fill=TEXT):
    return ''.join(f'<rect x="{x + d * s - 7 * s}" y="{y - 11 * s}" width="{14 * s}" height="{22 * s}" rx="{7 * s}" fill="{fill}"/>' for d in (-16, 16))


def gadget(x, y, r, inside=''):
    """The gadget; what is inside is drawn around 0,0 for a screen with radius 100."""
    sides = ''.join(f'<g transform="rotate({a} {x} {y})"><rect x="{x + r - 4}" y="{y - r * .13}" width="{r * .1}" height="{r * .26}" rx="{r * .03}" fill="#5b5866"/></g>' for a in (-24, 24))
    return (sides + dot(x, y, r, '#55525f') + dot(x, y, r * .985, '#24232b') + dot(x, y, r * .89, '#000') +
            f'<g transform="translate({x} {y}) scale({r * .89 / 100})">{inside}</g>')


HOME = t(0, -52, '9:36', 24) + t(0, -34, 'Thu, Dec 24', 9, SOFT) + eyes(0, -10, .55) + pill(-62, 12, 124, 32, 'Hold to talk', size=12) + pill(-46, 54, 42, 19, 'Tasks', '#24242f', TEXT, 8) + pill(4, 54, 42, 19, 'Settings', '#24242f', TEXT, 8)
PIN = eyes(0, -46, .7) + t(0, -12, 'Type this PIN on your phone', 10, SOFT) + title(0, 26, '482 913', 27)


def computer(x, y, w=250, label='', inside=''):
    h = w * .62
    return (box(x, y, w, h, 16, INK, '#55525f', 6) + f'<path d="M{x - 26} {y + h + 14}h{w + 52}l-14 18h-{w + 24}z" fill="#55525f"/>' +
            inside + (t(x + w / 2, y + h + 74, label, 28) if label else ''))


def nodface(x, y, r):
    return dot(x, y, r, '#34333f') + dot(x, y, r * .72, TEXT) + eyes(x, y, r / 48, INK) + dot(x + r * .62, y - r * .62, r * .3, PINK)


def phone(x, y, w, h, inside):
    return box(x, y, w, h, 34, INK, '#55525f', 7) + inside


def bluetooth(x, y, s, color=TEXT):
    return line(f'M{x - 11 * s} {y - 11 * s}L{x + 11 * s} {y + 11 * s}L{x} {y + 22 * s}V{y - 22 * s}L{x + 11 * s} {y - 11 * s}L{x - 11 * s} {y + 11 * s}', color, 4 * s)


def wifi(x, y, s, color=PINK):
    arcs = ''.join(line(f'M{x - a * s} {y - a * .62 * s}A{a * 1.25 * s} {a * 1.25 * s} 0 0 1 {x + a * s} {y - a * .62 * s}', color, 9 * s) for a in (18, 38, 58))
    return arcs + dot(x, y + 4 * s, 8 * s, color)


def lock(x, y, s, color=PLUM):
    return line(f'M{x - 11 * s} {y}v{-9 * s}a{11 * s} {11 * s} 0 0 1 {22 * s} 0v{9 * s}', color, 5 * s) + box(x - 18 * s, y - 2 * s, 36 * s, 28 * s, 6 * s, color, 'none', 0)


def window(x, y, w, h, inside, bar=''):
    return (box(x, y, w, h, 22, INK, '#55525f', 4) + ''.join(dot(x + 34 + i * 28, y + 34, 8, '#55525f') for i in range(3)) +
            (box(x + 130, y + 14, w - 160, 40, 20, RAISED, 'none', 0) + t(x + 154, y + 41, bar, 21, SOFT, anchor='start') if bar else '') +
            line(f'M{x + 2} {y + 68}h{w - 4}', LINE, 2) + inside)


def mono(x, y, s, fill=TEXT, size=24):
    return t(x, y, s, size, fill, 400, 'start', 'Consolas, Menlo, monospace', 'xml:space="preserve"')


def need():
    return RAISED, (
        gadget(300, 270, 185, HOME) + title(300, 535, 'The 1.75C display') + t(300, 577, 'with the C at the end', 27, SOFT) +
        computer(610, 130, 210, inside=nodface(715, 195, 38)) + title(715, 370, 'Your Nod', 27) + t(715, 406, 'self-hosted', 25, SOFT) +
        wifi(1010, 235, 1.15) + title(1010, 370, '2.4 GHz', 27) + t(1010, 406, 'Wi-Fi', 25, SOFT) +
        # a USB-C cable
        line('M650 520C690 450 760 600 810 520S920 470 940 520', TEXT, 11) + box(608, 498, 54, 44, 10, PINK, 'none', 0) + box(588, 508, 24, 24, 8, SOFT, 'none', 0) +
        box(925, 498, 54, 44, 10, PINK, 'none', 0) + box(975, 504, 34, 32, 4, SOFT, 'none', 0) + title(800, 610, 'USB data cable', 27))


def address():
    return RAISED, (
        gadget(190, 300, 140, HOME) + t(190, 500, 'Anywhere', 30) +
        line('M352 300H880', PINK, 46) + lock(424, 296, .75) + t(632, 311, 'https://nod.example.com', 30, PLUM, 600) +
        box(850, 120, 290, 390, 30, INK, '#55525f', 5) + nodface(995, 190, 36) + title(995, 265, 'Your Nod', 25) +
        pill(872, 279, 246, 46, '/api/gadget', size=25) + ''.join(box(872, y, 246, 46, 23, RAISED, LINE) + t(980, y + 32, s, 25, SOFT) + lock(1086, y + 20, .62, SOFT) for y, s in ((342, 'Chats'), (402, 'Settings'))) +
        t(995, 484, 'stay closed', 22, SOFT) + title(600, 600, 'Only the gadget’s part is open', 32))


def addon():
    rows = [('$ git clone https://github.com/chartmann1590/Nod-Gadget.git', TEXT), ('$ sh Nod-Gadget/nod-server/add-gadget.sh ~/nod https://nod.example.com', TEXT), ('', TEXT),
            ('Added the gadget files.', SOFT), ('Building and restarting Nod...', SOFT), ('Done. Nod answers gadgets at https://nod.example.com', PINK)]
    return RAISED, (window(80, 80, 1040, 390, ''.join(mono(116, 196 + i * 46, s, c, 23) for i, (s, c) in enumerate(rows))) +
                    nodface(170, 565, 42) + title(240, 560, 'Nod gets a Devices page', 31, anchor='start') + t(240, 600, 'Your chats, memory and keys stay as they are', 27, SOFT, anchor='start'))


def firmware():
    listed = box(180, 330, 460, 178, 18, '#24242f', 'none', 0) + t(208, 372, 'Connect to a serial port', 23, SOFT, anchor='start') + box(196, 392, 428, 50, 12, PINK, 'none', 0) + t(216, 425, 'USB JTAG/serial debug unit', 24, PLUM, 600, 'start') + t(608, 486, 'Connect', 23, PINK, 600, 'end')
    return RAISED, (window(80, 80, 660, 480, title(410, 205, 'Install the firmware', 32) + pill(265, 236, 290, 64, 'Install') + listed, 'chartmann1590.github.io/Nod-Gadget/install') +
                    line('M744 470C840 470 800 330 868 330', TEXT, 11) + gadget(995, 300, 145, title(0, 2, '64%', 34) + t(0, 26, 'installing', 11, SOFT) + line('M0 -84A84 84 0 1 1 -65 53', PINK, 7)) +
                    title(995, 520, 'Chrome or Edge', 27) + t(995, 558, 'on a computer', 26, SOFT))


def connect():
    dialog = box(712, 225, 316, 236, 28, '#24242f', 'none', 0) + title(870, 275, 'Pair with gadget?', 21) + box(742, 300, 256, 64, 14, INK, PINK, 3) + title(870, 343, '482 913', 30) + t(990, 425, 'Pair', 26, PINK, 600, 'end') + t(890, 425, 'Cancel', 26, SOFT, 500, 'end')
    return RAISED, (gadget(300, 290, 200, PIN) + ''.join(dot(540 + i * 34, 290, 6) for i in range(5)) + bluetooth(608, 225, 1.3) +
                    phone(690, 60, 360, 640, title(870, 150, 'Find my gadget', 24) + dialog) + title(300, 570, 'Same six digits', 31) + t(300, 610, 'on both screens', 27, SOFT))


def code():
    return RAISED, (window(70, 90, 600, 470, title(110, 220, 'Devices', 32, anchor='start') + pill(440, 186, 190, 52, 'Add device', size=24) +
                           box(110, 266, 520, 250, 20, RAISED) + t(140, 316, 'Enter this code on the gadget', 25, SOFT, anchor='start') + title(140, 388, '213 259', 54, anchor='start') + t(140, 446, 'Address', 22, SOFT, anchor='start') + t(140, 482, 'https://nod.example.com', 27, anchor='start'), 'Nod') +
                    line('M690 325h64m-22 -22l22 22l-22 22', PINK, 8) +
                    phone(790, 40, 340, 700, title(960, 130, 'Connect to Nod', 24) + box(816, 170, 288, 84, 16, '#24242f', 'none', 0) + t(836, 202, 'Address', 19, SOFT, anchor='start') + t(836, 234, 'https://nod.example.com', 21, anchor='start') +
                          box(816, 272, 288, 84, 16, '#24242f', 'none', 0) + t(836, 304, 'Code', 19, SOFT, anchor='start') + t(836, 336, '213259', 23, anchor='start') + pill(816, 382, 288, 66, 'Connect', size=26) + t(960, 500, 'Paired', 27, PINK, 600)))


def use():
    call = lambda y, a, b, c: title(800, y, a, 34, fill=PLUM, anchor='start') + t(800, y + 44, b, 28, PLUM, 500, 'start') + t(800, y + 82, c, 28, PLUM, 500, 'start')
    return PINK, (gadget(380, 337, 270, HOME) + line('M646 222H770', PLUM, 5) + line('M646 452H770', PLUM, 5) + dot(646, 222, 9, PLUM) + dot(646, 452, 9, PLUM) +
                  call(196, 'Top button', 'Press: screen on', 'Hold: talk, let go to send') + call(426, 'Bottom button', 'Press: screen off', 'Hold: power off'))


def away():
    return RAISED, (gadget(220, 290, 150, HOME) + line('M392 290H508', PINK, 6, '2 16') + bluetooth(450, 232, 1.2) +
                    phone(530, 110, 190, 360, dot(625, 250, 62, '#050507') + line('M625 200A50 50 0 1 1 581 226', PINK, 7) + eyes(625, 250, .9) + t(625, 370, 'Sharing', 22, SOFT)) +
                    line('M740 290H896', PINK, 6, '2 16') + lock(818, 240, 1, TEXT) + computer(910, 200, 210, inside=nodface(1015, 265, 38)) +
                    t(220, 500, 'Gadget', 28) + t(625, 530, 'Your phone', 28) + t(1015, 420, 'Your Nod', 28) + title(600, 615, 'No Wi-Fi, no hotspot, still online', 32))


def tasks():
    row = lambda y, a, b, hot: box(-72, y, 144, 32, 13, '#000', PINK if hot else '#24242f', 1.2) + t(-60, y + 13, a, 9, anchor='start') + t(-60, y + 25, b, 8.5, PINK if hot else SOFT, anchor='start')
    lst = t(0, -62, 'Tasks', 12) + row(-50, 'Plan the weekend trip', 'Nod - needs you', True) + row(-13, 'Morning brief', 'Nod - Tomorrow 8:00 AM', False) + row(24, 'Compare phone plans', 'Nod - working', False) + pill(-26, 64, 52, 20, 'Back', '#24242f', TEXT, 9)
    ask = t(0, -58, 'Nod asks', 12) + t(0, -34, 'Plan the weekend trip', 9.5, PINK) + t(0, -8, 'Mountains or the sea?', 11.5) + pill(-26, 64, 52, 20, 'Back', '#24242f', TEXT, 9)
    return RAISED, (gadget(320, 300, 235, lst) + line('M592 300h52m-20 -20l20 20l-20 20', PINK, 8) + gadget(890, 300, 235, ask) + title(600, 620, 'See what Nod is waiting for', 32))


def help():
    return RAISED, (gadget(330, 337, 230, eyes(0, -30, 1.1) + title(0, 46, '?', 62, fill=PINK)) +
                    ''.join(dot(690, y - 11, 9) + title(724, y, a, 28, anchor='start') + t(724, y + 38, b, 26, SOFT, anchor='start') for y, a, b in ((180, '2.4 GHz', 'Is the Wi-Fi the right kind?'), (290, 'The address', 'Does it open with Wi-Fi off?'), (400, 'The code', 'Is it a new one?'), (510, 'Phone app', 'Is that page open on the gadget?'))))


def banner():
    """The picture at the top of the Google Play page."""
    return PINK, (title(70, 215, 'Hold.', 78, fill=PLUM, anchor='start') + title(70, 305, 'Talk.', 78, fill=PLUM, anchor='start') + title(70, 395, 'Let go.', 78, fill=PLUM, anchor='start') + gadget(745, 250, 205, HOME))


SCENES = dict(need=need, address=address, addon=addon, firmware=firmware, connect=connect, code=code, use=use, away=away, tasks=tasks, help=help)

if __name__ == '__main__':
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for name in sys.argv[2:] or SCENES:
        w, h = (1024, 500) if name == 'banner' else (W, H)
        back, drawing = (banner if name == 'banner' else SCENES[name])()
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            page = Path(tmp, 'p.html')
            page.write_text(f'''<!doctype html><meta charset="utf-8"><style>
@font-face{{font-family:Unbounded;src:url({(ASSETS / 'unbounded.woff2').resolve().as_uri()});font-weight:400 700}}
@font-face{{font-family:Figtree;src:url({(ASSETS / 'figtree.woff2').resolve().as_uri()});font-weight:400 700}}
body{{margin:0;background:{back}}}svg{{display:block}}</style><svg width="{w}" height="{h}" viewBox="0 0 {w} {h}">{drawing}</svg>''', 'utf-8')
            shot = Path(tmp, 's.png')
            subprocess.run([CHROME, '--headless=new', '--disable-gpu', '--hide-scrollbars', '--allow-file-access-from-files', f'--user-data-dir={tmp}/c',
                            f'--window-size={w},{h + 200}', '--virtual-time-budget=2000', f'--screenshot={shot}', page.as_uri()], check=True, capture_output=True, timeout=60)
            picture = Image.open(shot).convert('RGB').crop((0, 0, w, h))
            if name == 'banner':
                picture.save(out / 'banner.png')
            else:
                picture.save(out / f'{name}.webp', quality=88, method=6)
