import base64, io, re, subprocess, sys, time
import xml.etree.ElementTree as ET
from PIL import Image
PKG = "io.github.chartmann1590.nodgadget.helper"
ACT = f"{PKG}/io.github.chartmann1590.nod_gadget.MainActivity"
WHICH, API = sys.argv[1], int(sys.argv[2])
fails = []

def sh(*a, timeout=120):
    try: return subprocess.run(["adb", *a], capture_output=True, timeout=timeout).stdout.decode(errors="replace")
    except subprocess.TimeoutExpired: return "TIMEOUT"
def shell(c, **k): return sh("shell", c, **k)
def result(name, ok, detail=""):
    print(f"RESULT|{name}|{'PASS' if ok else 'FAIL'}|{str(detail)[:500]}", flush=True)
    if not ok: fails.append(name)
def shot(name):
    raw = subprocess.run(["adb", "exec-out", "screencap", "-p"], capture_output=True, timeout=60).stdout
    try: im = Image.open(io.BytesIO(raw)).convert("RGB")
    except Exception as e: print("shot failed", name, e); return
    im.thumbnail((360, 800)); b = io.BytesIO(); im.save(b, "JPEG", quality=55)
    d = base64.b64encode(b.getvalue()).decode(); print(f"SHOTBEGIN|{name}")
    for i in range(0, len(d), 4000): print("SHOT|" + d[i:i+4000])
    print(f"SHOTEND|{name}", flush=True)
def dump():
    for _ in range(4):
        shell("uiautomator dump /sdcard/ui.xml"); x = shell("cat /sdcard/ui.xml")
        try: return list(ET.fromstring(x[x.index("<?xml"):].strip()).iter("node"))
        except Exception: time.sleep(1.5)
    return []
def label(n): return n.get("text") or n.get("content-desc") or n.get("hint") or ""
def texts(): return [label(n) for n in dump() if label(n)]
def find(rx, nodes=None):
    for n in (dump() if nodes is None else nodes):
        for v in (n.get("text"), n.get("content-desc"), n.get("hint")):
            if v and re.search(rx, v): return n
def tap(n):
    a, b, c, d = map(int, re.findall(r"\d+", n.get("bounds"))); shell(f"input tap {(a+c)//2} {(b+d)//2}")
def go(rx, scrolls=0, wait=2.5):
    for i in range(scrolls + 3):
        n = find(rx)
        if n is not None: tap(n); time.sleep(wait); return True
        if i < scrolls: shell("input swipe 500 1500 500 800 400"); time.sleep(1)
        else: time.sleep(1.5)
    print("NOT FOUND", rx, texts()[:25]); return False
def back(): shell("input keyevent 4"); time.sleep(1.5)
def up():
    for _ in range(6): shell("input swipe 500 700 500 1700 250")
    time.sleep(.8)
def pid(): return shell(f"pidof {PKG}").strip()
def start(wait=9): print(shell(f"am start -W -n {ACT}").replace("\n", " | ")); time.sleep(wait)
def front(): return PKG in shell("dumpsys activity activities | grep -E 'topResumedActivity|mResumedActivity|ResumedActivity'")
seen = set()
def health(tag, want_front=True):
    log = sh("logcat", "-d", "-v", "threadtime"); crash = sh("logcat", "-d", "-b", "crash")
    ours = f"Process: {PKG}" in crash or f">>> {PKG}" in crash or f"ANR in {PKG}" in log
    print("DARTERR", [l[31:260] for l in log.splitlines() if re.search(r"E/flutter|E flutter|Unhandled Exception", l)][:6])
    result(tag, bool(pid()) and not ours and (front() or not want_front), f"pid={pid()} crash={ours} front={front()}")
    if ours and tag not in seen: seen.add(tag); print("TRACE\n" + crash[-6000:])
    sh("logcat", "-c"); sh("logcat", "-b", "crash", "-c")
    return ours

def install():
    r = subprocess.run(["adb", "install", "app.apk"], capture_output=True, timeout=600); print(r.stdout, r.stderr[-300:])
    print(shell(f"dumpsys package {PKG} | grep -E 'versionName|versionCode|targetSdk' | head -3"))
    sh("logcat", "-G", "8M"); sh("logcat", "-c"); sh("logcat", "-b", "crash", "-c")

def old():
    install(); start(); shot("old-first"); 
    crash = sh("logcat", "-d", "-b", "crash"); hit = f"Process: {PKG}" in crash
    result("version 1 crashes on opening", hit, f"pid={pid()}")
    print("TRACE\n" + crash[:7000])
    for i in range(3): start(4)
    shot("old-again"); print(texts()[:8])

def allow(rx, n=1):
    for _ in range(n):
        if not go(rx, wait=2): return False
    return True

def new():
    install()
    shell("cmd bluetooth_manager disable; svc bluetooth disable"); time.sleep(3); start(10); shot("0-bluetooth-off")
    print("bluetooth_on", shell("settings get global bluetooth_on").strip())
    result("Bluetooth off: the example can be opened", find(r"^Look around without a gadget") is not None, texts()[:8])
    go(r"^Find my gadget"); shot("0-bluetooth-off-search")
    for _ in range(3):
        n = find(r"(?i)^(allow|while using the app)$")
        if n is None: break
        tap(n); time.sleep(2)
    time.sleep(2); print("search with Bluetooth off:", texts()[:8]); health("Bluetooth off")
    shell(f"am force-stop {PKG}; pm clear {PKG}; cmd bluetooth_manager enable; svc bluetooth enable"); time.sleep(5)
    start(12); shot("1-first"); t = texts(); print(t[:20])
    result("first page shows", any("Find my gadget" in x for x in t), t[:8]); health("first start")
    for i in range(3): shell(f"am force-stop {PKG}"); start(5); 
    health("opened three more times")
    # A reviewer refuses everything first
    result("search button", go(r"^Find my gadget")); shot("2-search")
    for _ in range(3):
        n = find(r"(?i)^(don.t allow|deny)$")
        if n is None: break
        tap(n); time.sleep(2)
    time.sleep(2); shot("3-refused"); print(texts()[:12]); health("search, permission refused")
    go(r"^(Try again|Find my gadget)")
    for _ in range(4):
        n = find(r"(?i)^(allow|while using the app|only this time)$")
        if n is None: break
        tap(n); time.sleep(2.5)
    time.sleep(3); shot("4-allowed"); print(texts()[:12]); health("search, permission given")
    shell(f"am force-stop {PKG}"); start(6)
    go(r"^Set up a new gadget", 2); shot("5-guide"); health("guide")
    for ch in ("What you need", "Install the firmware", "Pair|Connect"):
        if go(ch, 3): time.sleep(1); back()
    time.sleep(8); shot("6-guide-ad"); health("guide chapters and its ad"); back()
    go(r"^About this app", 2); shot("7-about"); 
    if go(r"^Licenses", 3, 5): back()
    health("about"); back()
    # The example gadget: what the review notes tell Google to press
    result("example opens", go(r"^Look around without a gadget", 2)); time.sleep(12); shot("8-example"); health("example, with ad")
    go(r"^Ring my gadget"); go(r"^Stop ringing"); health("ring")
    go(r"^Show me the way", 1); time.sleep(4); shot("9-way"); health("show me the way"); back()
    up(); result("location switch", go(r"^Save its last location", 3)); shot("10-notice")
    result("notice before permission", find(r"Use your location|Continue") is not None); go(r"^Continue$")
    for _ in range(4):
        shot("11-perm"); n = find(r"(?i)^(allow all the time|allow only while using the app|while using the app|allow)$")
        if n is None: break
        tap(n); time.sleep(3)
    for _ in range(4):
        if front(): break
        back()
    if not front(): start(5)
    time.sleep(2); shot("12-after-perm"); print(texts()[:14]); health("location switch and permissions")
    print(shell(f"dumpsys package {PKG} | grep -E 'LOCATION.*granted'"))
    sh("emu", "geo", "fix", "-73.93", "42.81")
    for page in (r"^Talk to", r"^Wi-Fi", r"^Nod server", r"^Firmware", r"^Details"):
        if not front(): print("left the app, opening it again"); start(5)
        if find(r"This is an example") is None: up()
        if find(r"^Look around without a gadget") is not None: go(r"^Look around without a gadget")
        ok = go(page, 7, 6); shot("page-" + re.sub(r"\W", "", page)); result("opens " + page, ok)
        if page == r"^Firmware":
            t = texts()
            if any("download failed" in x for x in t): go(r"^Try again", 1, 8); shot("page-Firmware-again"); t = texts()
            result("firmware page reads GitHub", any("is ready" in x or "newest" in x.lower() for x in t), t)
        health("page " + page); back()
    up(); go(r"^More$"); go(r"^Restart$"); shot("restart-dialog")
    n = [x for x in dump() if label(x) == "Restart"]; 
    if n: tap(n[-1])
    time.sleep(5); shot("13-away"); print(texts()[:14]); health("restart of the example"); time.sleep(9)
    # Rotation, text size, dark mode, background, killed by the system, offline
    shell("settings put system accelerometer_rotation 0; settings put system user_rotation 1"); time.sleep(4); shot("14-landscape")
    shell("settings put system user_rotation 0; settings put system font_scale 1.3; cmd uimode night yes"); time.sleep(4); shot("15-dark-large"); health("rotation, large text, dark mode")
    shell("settings put system font_scale 1.0"); shell("input keyevent 3"); time.sleep(3); shell(f"am kill {PKG}"); time.sleep(2); start(6); health("closed by the system and opened again")
    shell("cmd appops set %s RUN_IN_BACKGROUND allow" % PKG)
    shell("input keyevent 3"); time.sleep(2); shell("am force-stop " + PKG)
    r = subprocess.run(["adb", "install", "-r", "app.apk"], capture_output=True, timeout=600); time.sleep(8); health("updated while closed", False) if pid() else print("not running after update: fine")
    sh("logcat", "-c")
    shell("svc wifi disable; svc data disable; cmd connectivity airplane-mode enable"); time.sleep(3); start(8); shot("16-offline"); health("opened offline")
    result("offline: the example opens", go(r"^Look around without a gadget", 2)); go(r"^Firmware", 8, 6); shot("17-offline-firmware"); health("offline firmware page"); 
    print(shell(f"monkey -p {PKG} --pct-syskeys 0 --pct-appswitch 5 --throttle 60 -s 7 2500", timeout=400)[-400:]); 
    start(4); health("2500 random touches, offline"); shot("18-end")

try: globals()[WHICH]()
except Exception as e:
    import traceback; traceback.print_exc(file=sys.stdout); shot("exception"); result("harness", False, repr(e))
print("SUMMARY fails:", fails)
