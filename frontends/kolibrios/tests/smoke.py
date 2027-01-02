#!/usr/bin/env python3
"""Smoke test: use the browser as a person does, with real keys and clicks.

Usage: smoke.py SOCKET CAPTURE [fr|us] [NAME...]
SOCKET is the monitor of a QEMU that shows the browser at about:welcome,
CAPTURE the file where QEMU writes the network traffic (filter-dump). Give the
keyboard layout of the system in it. With NAMEs only these checks run. A
picture of each failure is written next to SOCKET. The result is 1 if a check
failed. The check "name" needs the internet. SMOKE_PORT sets the port of the test
site, so that several of these tests can run at the same time.
"""
import http.server
import os
import re
import socket
import sys
import threading
import time
import urllib.parse

PORT = int(os.environ.get("SMOKE_PORT", "8200"))
SITE = f"10.0.2.2:{PORT}"
GREEN = (0, 200, 80)
CHECKS = []
US = {" ": "spc", ".": "dot", "/": "slash", "-": "minus", ",": "comma", ";": "semicolon",
      ":": "shift-semicolon", "?": "shift-slash", "=": "equal", "_": "shift-minus", "'": "apostrophe"}
FR = {" ": "spc", "a": "q", "q": "a", "z": "w", "w": "z", "m": "semicolon", ",": "m", ";": "comma",
      ":": "dot", ".": "shift-comma", "/": "shift-dot", "?": "shift-m", "=": "equal", "&": "1",
      "é": "2", "'": "4", "-": "6", "è": "7", "_": "8", "ç": "9", "à": "0"}
PAGE = """<!DOCTYPE html><title>%(name)s</title>
<style>body{margin:0;height:4000px;background:rgb(0,200,80)}
form,a,#d{position:absolute;left:20px;width:300px;height:30px;font-size:16px}
form{top:20px;width:600px}input{height:30px;width:300px;box-sizing:border-box}
button{width:120px;height:30px}a{top:80px;background:#fff}#d{top:140px;background:#ccc}</style>
<form action="/got"><input name="q" id="q"> <button>Send</button></form>
<a href="/linked">link</a><div id="d">button of a script</div>
<script>
function tell(t){fetch("/event/%(name)s/"+encodeURIComponent(t))}
document.getElementById("d").onclick=function(){tell("click")};
var last=0;addEventListener("scroll",function(){var y=scrollY;if(y!=last){last=y;tell("scroll "+(y>1000?"far":y>0?"down":"top"))}});
document.getElementById("q").oninput=function(){tell("input "+this.value)};
%(more)s
tell("ready");
</script>"""
BUSY = "setInterval(function(){var e=Date.now()+80;while(Date.now()<e);},100);"


def page_name(path):
    """Return the name of the test page at PATH."""
    return re.sub("[^a-z]", "", path.split("?")[0]) or "home"


class Site(http.server.BaseHTTPRequestHandler):
    """A small site that notes each request."""

    seen = []

    def do_GET(self):
        """Answer with the test page, a path with "slow" after 20 s."""
        path = urllib.parse.unquote_plus(self.path)
        Site.seen.append(path)
        if path.startswith("/slow"):
            time.sleep(20)
        name = page_name(path)
        text = b"" if path.startswith("/event") else (
            PAGE % {"name": name, "more": BUSY if name == "busy" else ""}).encode()
        try:
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(text)))
            self.end_headers()
            self.wfile.write(text)
        except OSError:
            pass

    def log_message(self, *args):
        """Write nothing."""


class Screen:
    """One picture of the screen."""

    def __init__(self, path):
        with open(path, "rb") as file:
            data = file.read()
        head = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
        self.w, self.h = int(head[1]), int(head[2])
        self.data = data[head.end():]

    def at(self, x, y):
        """Return the colour of a point."""
        i = (y * self.w + x) * 3
        return tuple(self.data[i:i + 3])

    def page(self):
        """Return left, top and right of the green test page, None without it."""
        y = self.h // 2
        line = [x for x in range(self.w) if self.at(x, y) == GREEN]
        if len(line) < self.w // 2:
            return None
        x, top = line[0] + 2, y
        while top > 0 and self.at(x, top - 1) == GREEN:
            top -= 1
        return line[0], top, line[-1]

    def changed(self, other, bottom):
        """Count the points above BOTTOM that differ from another picture."""
        end = bottom * self.w * 3
        a, b = self.data[:end], other.data[:end]
        return sum(a[i:i + 3] != b[i:i + 3] for i in range(0, end, 3))


class Machine:
    """The keys, the mouse and the screen of the emulator."""

    def __init__(self, path, capture, layout):
        self.dir = os.path.dirname(os.path.abspath(path))
        self.capture = capture
        self.keys = FR if layout == "fr" else US
        self.digits = "shift-" if layout == "fr" else ""
        self.monitor = socket.socket(socket.AF_UNIX)
        self.monitor.connect(path)
        self.monitor.settimeout(10)
        self.answer()
        first = self.look()
        self.x, self.y = first.w // 2, first.h // 2
        self.left, self.top, self.right = 5, 57, first.w - 25

    def answer(self):
        """Read until the monitor is ready again."""
        text = b""
        while not text.rstrip().endswith(b"(qemu)"):
            text += self.monitor.recv(65536)

    def send(self, command, pause=0.0):
        """Run one command of the monitor."""
        self.monitor.sendall(command.encode() + b"\n")
        self.answer()
        time.sleep(pause)

    def look(self):
        """Take a picture of the screen."""
        name = os.path.join(self.dir, "smoke.ppm")
        self.send("screendump " + name)
        return Screen(name)

    def key(self, name, hold=30, pause=0.08):
        """Press one key, or several together."""
        self.send(f"sendkey {name} {hold}", pause)

    def type(self, text, hold=30, pause=0.08):
        """Type on the layout of the system."""
        for c in text:
            self.key(self.digits + c if c.isdigit() else self.keys.get(c, c), hold, pause)

    def click(self, x, y):
        """Click a point. The pointer goes in small steps, larger ones are sped up by the system."""
        while (self.x, self.y) != (x, y):
            dx, dy = max(-2, min(2, x - self.x)), max(-2, min(2, y - self.y))
            self.send(f"mouse_move {dx} {dy}", 0.008)
            self.x, self.y = self.x + dx, self.y + dy
        time.sleep(0.1)
        self.send("mouse_button 1", 0.1)
        self.send("mouse_button 0", 0.1)

    def in_page(self, x, y):
        """Click a point of the page."""
        self.click(self.left + x, self.top + y)

    def tool(self, name):
        """Click a button of the toolbar or the address field."""
        x = {"back": 13, "forward": 64, "stop": 91, "reload": 117, "address": 400}[name]
        self.click(self.left + x, self.top - 18)

    def address(self, text, **speed):
        """Put a text in the address field."""
        self.tool("address")
        self.key("ctrl-u")
        self.type(text, **speed)

    def go(self, text, **speed):
        """Put an address in the address field and press Enter."""
        self.address(text, **speed)
        self.key("ret")


def check(action):
    """Add a check to the list."""
    CHECKS.append(action)
    return action


def wait(test, what, seconds=8):
    """Wait until TEST is true."""
    end = time.time() + seconds
    while time.time() < end:
        if test():
            return
        time.sleep(0.1)
    raise AssertionError(what)


def asked(path, since=0, seconds=8):
    """Wait until the browser asks for PATH."""
    wait(lambda: path in Site.seen[since:], f"no request for {path}", seconds)


def opened(m, path, **speed):
    """Type an address of the test site and wait until its page works."""
    n = len(Site.seen)
    m.go(SITE + path, **speed)
    asked(path, n)
    asked(f"/event/{page_name(path)}/ready", n)
    time.sleep(0.3)


def answered(m, text):
    """Type a text that is not an address, Enter must change something on the screen."""
    m.address(text)
    time.sleep(0.5)
    before = m.look()
    m.key("ret")
    time.sleep(3)
    assert m.look().changed(before, before.h - 30) > 200, "nothing on the screen changed after Enter"


@check
def start(m):
    """The first address that is typed after the start opens."""
    opened(m, "/start")
    place = m.look().page()
    assert place, "the page is not on the screen"
    m.left, m.top, m.right = place


@check
def name(m):
    """The name of a site without http:// opens."""
    before, size = m.look(), os.path.getsize(m.capture)
    m.go("www.google.com")

    def sent():
        with open(m.capture, "rb") as file:
            file.seek(size)
            return b"www.google.com" in file.read()

    wait(sent, "nothing was sent to the site", 15)
    wait(lambda: m.look().changed(before, before.h - 60) > 20000, "the page did not change", 20)


@check
def wrong(m):
    """An address with a typing error gives a visible answer and can be corrected."""
    opened(m, "/wrong")
    answered(m, "10.0.2;2")
    n = len(Site.seen)
    m.key("backspace")
    m.key("backspace")
    m.type(f".2:{PORT}/corrected")
    m.key("ret")
    asked("/corrected", n)


@check
def words(m):
    """Words that are not an address give a visible answer."""
    opened(m, "/words")
    answered(m, "some words")


@check
def spaces(m):
    """Spaces around an address do no harm."""
    opened(m, "/before")
    n = len(Site.seen)
    m.go(f" {SITE}/spaces ")
    asked("/spaces", n)


@check
def edit(m):
    """Corrections inside an address with the arrows, Backspace, Delete, Home and End."""
    n = len(Site.seen)
    m.address(f"0.0.2.2:{PORT}/ediit")
    for key in ("left", "backspace", "end", "home"):
        m.key(key)
    m.type("1")
    m.key("end")
    m.type("x")
    m.key("left")
    m.key("delete")
    m.key("ret")
    asked("/edit", n)


@check
def fast(m):
    """No character and no Shift is lost when somebody types fast."""
    opened(m, "/a.b.c/d.e.f/g.h.i/j.k.l/12.34.56", hold=12, pause=0.02)


@check
def keypad(m):
    """The Enter key of the number pad works too."""
    n = len(Site.seen)
    m.address(SITE + "/keypad")
    m.key("kp_enter")
    asked("/keypad", n)


@check
def link(m):
    """A link opens, Back, Forward and Reload work."""
    opened(m, "/link")
    for action, path in ((lambda: m.in_page(40, 95), "/linked"), (lambda: m.tool("back"), "/link"),
                         (lambda: m.tool("forward"), "/linked"), (lambda: m.tool("reload"), "/linked")):
        n = len(Site.seen)
        action()
        asked(f"/event{path}/ready", n)
        time.sleep(0.5)


@check
def script(m):
    """A click reaches the script of the page."""
    opened(m, "/script")
    n = len(Site.seen)
    m.in_page(40, 155)
    asked("/event/script/click", n)


@check
def form(m):
    """Text in a field of a page arrives, sent with Enter and with the button."""
    text = "été à la plage" if m.keys is FR else "a day out"
    for send in (lambda: m.key("ret"), lambda: m.in_page(380, 35)):
        opened(m, "/form")
        n = len(Site.seen)
        m.in_page(100, 35)
        m.type(text)
        asked(f"/event/form/input {text}", n)
        send()
        asked(f"/got?q={text}", n)
        time.sleep(0.5)


@check
def inside(m):
    """Home and End move inside a field of a page."""
    opened(m, "/inside")
    n = len(Site.seen)
    m.in_page(100, 35)
    m.type("bc")
    m.key("home")
    m.type("a")
    m.key("end")
    m.type("d")
    asked("/event/inside/input abcd", n)


@check
def scroll(m):
    """The page scrolls with the keys."""
    opened(m, "/scroll")
    n = len(Site.seen)
    m.in_page(600, 300)
    m.key("pgdn")
    asked("/event/scroll/scroll down", n)
    m.key("end")
    asked("/event/scroll/scroll far", n)
    m.key("home")
    asked("/event/scroll/scroll top", n)


@check
def error(m):
    """A site that does not answer gives an error page, the next address opens."""
    opened(m, "/error")
    m.go("10.0.2.2:1")
    wait(lambda: m.look().page() is None, "no error page", 20)
    opened(m, "/after")


@check
def slow(m):
    """Another address opens while a page is still loading, Stop works."""
    for path in ("/instead", "/stopped"):
        n = len(Site.seen)
        m.go(SITE + "/slow")
        asked("/slow", n)
        if path == "/stopped":
            m.tool("stop")
        opened(m, path)


@check
def busy(m):
    """The address field works while a script of the page is busy."""
    opened(m, "/busy")
    opened(m, "/quiet")


@check
def full(m):
    """F11 shows the page on the whole screen and F11 brings the toolbar back."""
    opened(m, "/full")
    m.key("f11")
    wait(lambda: (m.look().page() or (99, 99))[1] < 10, "the page does not fill the screen")
    m.key("f11")
    wait(lambda: (m.look().page() or (0, 0))[1] == m.top, "the toolbar did not come back")
    opened(m, "/normal")


@check
def close(m):
    """The close button ends the browser."""
    opened(m, "/close")
    m.click(m.right, 10)
    wait(lambda: m.look().page() is None, "the window is still there")


def main():
    """Run the checks."""
    layout = sys.argv[3] if len(sys.argv) > 3 else "us"
    site = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Site)
    site.daemon_threads = True
    threading.Thread(target=site.serve_forever, daemon=True).start()
    m = Machine(sys.argv[1], sys.argv[2], layout)
    names, bad = sys.argv[4:], 0
    for action in CHECKS:
        title = action.__name__
        if names and title not in names + ["start"]:
            continue
        begin, count, result = time.time(), len(Site.seen), "ok  "
        try:
            action(m)
        except AssertionError as problem:
            bad += 1
            result = "FAIL"
            print(f"     {problem}, the browser asked for {Site.seen[count:]}"[:500])
            m.look()
            os.replace(os.path.join(m.dir, "smoke.ppm"), os.path.join(m.dir, f"fail-{title}.ppm"))
        print(f"{result} {title:8} {time.time() - begin:5.1f} s  {action.__doc__}", flush=True)
    print(f"{bad} failed")
    sys.exit(bad > 0)


if __name__ == "__main__":
    main()
