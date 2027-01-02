#!/usr/bin/env python3
"""Synthetic-event GUI test under Xvfb (Born 2.13.0).

Builds a small gui program with the given compiler, opens it on an
X display (spawns Xvfb when DISPLAY is unset), and drives it with
XSendEvent mouse/key events: menu open + item click, key down/up
with gui.keyHeld, mouse drag on a canvas, layout positions, PNG +
BMP decode of generated fixtures, and timer firings. Asserts on the
program's stdout lines. This is the event-level proof that the
headless test cases (tests/cases/157-gui-layout-image.born and
friends) cannot provide on a machine without a display.

    python3 tools/test_gui_xvfb.py [--born ./born-born2]
    python3 tools/test_gui_xvfb.py --born ./born

Exit code 0 = all checks passed. Skips (exit 0, SKIP printed) when
neither DISPLAY nor Xvfb is available.
"""
import argparse
import ctypes
import os
import select
import struct
import subprocess
import sys
import tempfile
import time
import zlib

PROGRAM = r'''
import gui

start
  var png = gui.loadImage("fixture.png")
  var bmp = gui.loadImage("fixture.bmp")
  out "png {gui.imageWidth(png)}x{gui.imageHeight(png)} {gui.imagePixelAt(png, 1, 0)}"
  out "bmp {gui.imageWidth(bmp)}x{gui.imageHeight(bmp)} {gui.imagePixelAt(bmp, 0, 1)}"
  gui.window("Born Gui Synthetic", 480, 360)
  var fileMenu = gui.menu("File")
  var clearItem = gui.menuItem(fileMenu, "Clear")
  var quitItem = gui.menuItem(fileMenu, "Quit")
  var page = gui.col(0, 28, 10, 6)
  var toolbar = gui.row(0, 0, 4, 8)
  gui.add(page, toolbar)
  var btn = gui.button("Go", 0, 0, 80, 30)
  var lab = gui.label("Hi", 0, 0, 60, 30)
  gui.add(toolbar, btn)
  gui.add(toolbar, lab)
  var canvas = gui.canvas(0, 0, 300, 180)
  gui.add(page, canvas)
  out "btn {gui.x(btn)},{gui.y(btn)} lab {gui.x(lab)},{gui.y(lab)}"
  out "toolbar {gui.w(toolbar)}x{gui.h(toolbar)} canvas {gui.x(canvas)},{gui.y(canvas)}"
  gui.canvasClear(canvas, 1053726)
  gui.canvasRect(canvas, 10, 10, 20, 20, 15680580)
  gui.canvasCircle(canvas, 100, 60, 15, 5355163)
  gui.canvasLine(canvas, 0, 0, 50, 50, 4286945)
  gui.canvasPixel(canvas, 5, 5, 16312046)
  out "pixels {gui.canvasPixelAt(canvas, 12, 18)} {gui.canvasPixelAt(canvas, 100, 60)} {gui.canvasPixelAt(canvas, 25, 25)} {gui.canvasPixelAt(canvas, 5, 5)} {gui.canvasPixelAt(canvas, 299, 179)}"
  var tick = gui.timer(50)
  var ticks = 0
  out "ready"
  var running = true
  while running and gui.poll()
    if gui.menuClicked(clearItem)
      out "menu clear"
    end
    if gui.menuClicked(quitItem)
      out "menu quit"
      running = false
    end
    if gui.key() != 0
      out "key {gui.key()} pressed={gui.keyPressed()} heldW={gui.keyHeld(87)}"
      if gui.key() == 27 and gui.keyPressed()
        running = false
      end
    end
    if gui.mouseDown()
      out "drag {gui.mouseX()},{gui.mouseY()}"
    end
    if gui.timerFired(tick)
      ticks += 1
      if ticks <= 3
        out "tick {ticks}"
      end
    end
  end
  out "done ticks>={ticks}"
  gui.close()
end
'''


def make_png(path):
    # 2x2 RGBA: red, green(half alpha) / blue, white. Filter 0 rows.
    raw = b"\x00" + bytes([255, 0, 0, 255, 0, 255, 0, 128])
    raw += b"\x00" + bytes([0, 0, 255, 255, 255, 255, 255, 255])

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", 2, 2, 8, 6, 0, 0, 0)
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
    data += chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")
    open(path, "wb").write(data)


def make_bmp(path):
    # 2x2 24bpp bottom-up: top row red/green, bottom blue/white.
    rows = [bytes([255, 0, 0, 255, 255, 255, 0, 0]),  # bottom: blue, white (BGR)
            bytes([0, 0, 255, 0, 255, 0, 0, 0])]      # top: red, green
    pixels = b"".join(rows)
    header = b"BM" + struct.pack("<IHHI", 54 + len(pixels), 0, 0, 54)
    dib = struct.pack("<IiiHHIIiiII", 40, 2, 2, 1, 24, 0, len(pixels), 0, 0, 0, 0)
    open(path, "wb").write(header + dib + pixels)


class X11:
    def __init__(self, display_name):
        self.lib = ctypes.CDLL("libX11.so.6")
        self.lib.XOpenDisplay.restype = ctypes.c_void_p
        self.lib.XOpenDisplay.argtypes = [ctypes.c_char_p]
        # Ignore BadWindow races when the app exits mid-click.
        handler = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p)
        self._err_handler = handler(lambda dpy, err: 0)
        self.lib.XSetErrorHandler(self._err_handler)
        self.dpy = self.lib.XOpenDisplay(display_name.encode())
        if not self.dpy:
            raise RuntimeError("cannot open display " + display_name)
        self.lib.XDefaultRootWindow.restype = ctypes.c_ulong
        self.lib.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
        self.root = self.lib.XDefaultRootWindow(self.dpy)

    def find_window(self, title, timeout=10.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            win = self._find(self.root, title)
            if win:
                return win
            time.sleep(0.1)
        raise RuntimeError("window not found: " + title)

    def _find(self, parent, title):
        lib = self.lib
        root_r = ctypes.c_ulong()
        parent_r = ctypes.c_ulong()
        children = ctypes.POINTER(ctypes.c_ulong)()
        n = ctypes.c_uint()
        lib.XQueryTree.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                                   ctypes.POINTER(ctypes.c_ulong),
                                   ctypes.POINTER(ctypes.c_ulong),
                                   ctypes.POINTER(ctypes.POINTER(ctypes.c_ulong)),
                                   ctypes.POINTER(ctypes.c_uint)]
        if not lib.XQueryTree(self.dpy, parent, ctypes.byref(root_r),
                              ctypes.byref(parent_r), ctypes.byref(children),
                              ctypes.byref(n)):
            return 0
        found = 0
        for i in range(n.value):
            win = children[i]
            name = ctypes.c_char_p()
            lib.XFetchName.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                                       ctypes.POINTER(ctypes.c_char_p)]
            if lib.XFetchName(self.dpy, win, ctypes.byref(name)) and name.value:
                if name.value.decode(errors="replace") == title:
                    found = win
                lib.XFree(ctypes.cast(name, ctypes.c_void_p))
            if not found:
                found = self._find(win, title)
            if found:
                break
        if children:
            lib.XFree(children)
        return found

    def send(self, win, ev_type, x=0, y=0, button=1, keysym=0, state=0):
        buf = ctypes.create_string_buffer(192)
        struct.pack_into("<i", buf, 0, ev_type)
        struct.pack_into("<Q", buf, 24, self.dpy)
        struct.pack_into("<Q", buf, 32, win)
        struct.pack_into("<Q", buf, 40, self.root)
        struct.pack_into("<ii", buf, 64, x, y)
        # Root coordinates must agree with the window's position:
        # Wine's X11 driver derives client coords from them.
        attrs = ctypes.create_string_buffer(256)
        self.lib.XGetWindowAttributes.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_void_p]
        self.lib.XGetWindowAttributes(self.dpy, win, attrs)
        wx, wy = struct.unpack_from("<ii", attrs, 0)
        struct.pack_into("<ii", buf, 72, wx + x, wy + y)
        struct.pack_into("<I", buf, 80, state)
        if keysym:
            self.lib.XKeysymToKeycode.restype = ctypes.c_ubyte
            self.lib.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
            keycode = self.lib.XKeysymToKeycode(self.dpy, keysym)
            struct.pack_into("<I", buf, 84, keycode)
        else:
            struct.pack_into("<I", buf, 84, button)
        mask = {2: 1, 3: 2, 4: 4, 5: 8, 6: 64}[ev_type]
        self.lib.XSendEvent.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                                        ctypes.c_int, ctypes.c_long, ctypes.c_void_p]
        self.lib.XSendEvent(self.dpy, win, 0, mask, buf)
        self.lib.XFlush.argtypes = [ctypes.c_void_p]
        self.lib.XFlush(self.dpy)

    def click(self, win, x, y):
        self.send(win, 4, x, y)
        time.sleep(0.15)
        self.send(win, 5, x, y)
        time.sleep(0.15)

    def key(self, win, keysym, press=True):
        self.send(win, 2 if press else 3, keysym=keysym)
        time.sleep(0.15)


def start_xvfb():
    for num in range(90, 120):
        if not os.path.exists(f"/tmp/.X{num}-lock"):
            proc = subprocess.Popen(
                ["Xvfb", f":{num}", "-screen", "0", "1024x768x24"],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for _ in range(50):
                if os.path.exists(f"/tmp/.X11-unix/X{num}"):
                    return proc, f":{num}"
                time.sleep(0.1)
            proc.kill()
    return None, None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--born", default="./born-born2")
    args = ap.parse_args()
    born = os.path.abspath(args.born)

    display = os.environ.get("DISPLAY")
    xvfb = None
    if not display:
        if not any(os.access(os.path.join(p, "Xvfb"), os.X_OK)
                   for p in os.environ.get("PATH", "").split(":")):
            print("SKIP: no DISPLAY and no Xvfb")
            return 0
        xvfb, display = start_xvfb()
        if not display:
            print("SKIP: Xvfb did not start")
            return 0

    checks = []

    def check(name, cond):
        checks.append((name, bool(cond)))
        print(("PASS " if cond else "FAIL ") + name)

    try:
        with tempfile.TemporaryDirectory() as td:
            make_png(os.path.join(td, "fixture.png"))
            make_bmp(os.path.join(td, "fixture.bmp"))
            src = os.path.join(td, "synthetic.born")
            open(src, "w").write(PROGRAM)
            exe = os.path.join(td, "synthetic")
            build = subprocess.run([born, "build", src, "-o", exe],
                                   capture_output=True, text=True)
            if build.returncode != 0:
                print(build.stdout, build.stderr)
                check("build synthetic program", False)
                return 1
            env = dict(os.environ, DISPLAY=display)
            proc = subprocess.Popen([exe], cwd=td, env=env,
                                    stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, text=True)
            lines = []

            def drain(seconds):
                end = time.time() + seconds
                while time.time() < end:
                    r, _, _ = select.select([proc.stdout], [], [], 0.1)
                    if r:
                        line = proc.stdout.readline()
                        if not line:
                            break
                        lines.append(line.rstrip("\n"))

            for _ in range(30):
                drain(0.2)
                if any("ready" in line for line in lines):
                    break
            x = X11(display)
            win = x.find_window("Born Gui Synthetic")
            # Menu: click "File" title, then "Clear" item.
            x.click(win, 24, 14)
            x.click(win, 60, 41)
            drain(1)
            # Key down/up W (keysym 0x77 = 'w').
            x.key(win, 0x77, press=True)
            drain(0.5)
            x.key(win, 0x77, press=False)
            drain(0.5)
            # Drag on the canvas (canvas at 10, 28+10+38+6=82 approx;
            # parse the printed position to be exact).
            cx = cy = None
            for line in lines:
                if "canvas " in line:
                    pos = line.split("canvas ")[1]
                    cx, cy = (int(v) for v in pos.split(","))
            if cx is not None:
                x.send(win, 4, cx + 20, cy + 20)
                time.sleep(0.15)
                x.send(win, 6, cx + 60, cy + 50, state=256)
                time.sleep(0.15)
                x.send(win, 5, cx + 60, cy + 50)
                time.sleep(0.15)
            drain(1)
            # Let the 50 ms timer fire at least 3 times.
            drain(0.6)
            # Escape quits.
            x.key(win, 0xFF1B, press=True)
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                check("program exits on Escape", False)
            drain(1)

            text = "\n".join(lines)
            print("--- program output ---")
            print(text)
            print("----------------------")
            # PNG pixel (1,0) = green alpha 128: 0x8000FF00.
            check("PNG decode + pixel", "png 2x2 2147548928" in text)
            # BMP pixel (0,1) = blue opaque: 0xFF0000FF.
            check("BMP decode + pixel", "bmp 2x2 4278190335" in text)
            # Layout: page pad 10 at y=28; toolbar pad 4 -> btn at
            # (14, 42); lab after btn 80 + gap 8 -> (102, 42).
            check("layout positions", "btn 14,42 lab 102,42" in text)
            check("layout auto-size", "toolbar 156x38" in text)
            check("canvas draw pixels",
                  "pixels 15680580 5355163 4286945 16312046 1053726" in text)
            check("menu item click", "menu clear" in text)
            check("key down + held", "key 87 pressed=true heldW=true" in text)
            check("key up", "key 87 pressed=false heldW=false" in text)
            check("mouse drag reported", "drag " in text)
            check("timer fired 3x", "tick 3" in text)
            check("clean exit", proc.returncode == 0 and "done ticks>=" in text)
    finally:
        if xvfb:
            xvfb.kill()
    failed = [n for n, ok in checks if not ok]
    print(f"{len(checks) - len(failed)}/{len(checks)} checks passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
