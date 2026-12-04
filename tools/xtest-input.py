#!/usr/bin/env python3
"""Pointer and key input through XTest on the local X display (Xvfb in tools/td-ui-test.sh), for gestures and
the keyboard in a scenario run. Needs python-xlib.

  xtest-input.py tap X Y                       press, 60 ms, release
  xtest-input.py double X Y X2 Y2 GAP_MS       two taps GAP_MS apart (press to press)
  xtest-input.py drag X Y DX DY MS             press, move evenly over MS ms, release where it stopped
  xtest-input.py key KEYSYM [MODIFIER...]      a key with modifiers held (Shift_L, Control_L), e.g. key F10 Shift_L
"""
import sys
import time

from Xlib import X, XK, display
from Xlib.ext import xtest

d = display.Display()


def move(x, y):
    xtest.fake_input(d, X.MotionNotify, x=int(x), y=int(y))
    d.sync()


def button(down):
    xtest.fake_input(d, X.ButtonPress if down else X.ButtonRelease, 1)
    d.sync()


def tap(x, y, hold=0.06):
    move(x, y)
    button(True)
    time.sleep(hold)
    button(False)


cmd = sys.argv[1]
if cmd == 'key':
    codes = [d.keysym_to_keycode(XK.string_to_keysym(name)) for name in sys.argv[3:] + [sys.argv[2]]]
    for code in codes:
        xtest.fake_input(d, X.KeyPress, code)
    for code in reversed(codes):
        xtest.fake_input(d, X.KeyRelease, code)
    d.sync()
    sys.exit(0)
args = [float(a) for a in sys.argv[2:]]
if cmd == 'tap':
    tap(*args[:2])
elif cmd == 'double':
    x, y, x2, y2, gap = args
    start = time.monotonic()
    tap(x, y, 0.05)
    time.sleep(max(gap / 1000 - (time.monotonic() - start), 0))
    tap(x2, y2, 0.05)
elif cmd == 'drag':
    x, y, dx, dy, ms = args
    steps = max(int(ms / 8), 2)
    move(x, y)
    button(True)
    for i in range(1, steps + 1):
        time.sleep(ms / 1000 / steps)
        move(x + dx * i / steps, y + dy * i / steps)
    button(False)
else:
    sys.exit(__doc__)
