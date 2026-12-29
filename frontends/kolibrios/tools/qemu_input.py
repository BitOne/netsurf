#!/usr/bin/env python3
"""Send mouse and keyboard actions to QEMU through its monitor.

Usage: qemu_input.py SOCKET ACTION...
Actions: wait:SECONDS  at:X,Y (set the known position)  to:X,Y  click  down  up
right  key:NAME  type:TEXT  shot:FILE
"""
import socket
import sys
import time

NAMES = {" ": "spc", ".": "dot", "/": "slash", "-": "minus", ",": "comma",
         ":": "shift-semicolon", "\n": "ret"}


def connect(monitor, path):
    """Connect to the monitor, which QEMU makes shortly after its start."""
    for _ in range(50):
        try:
            return monitor.connect(path)
        except OSError:
            time.sleep(0.2)
    monitor.connect(path)


def main():
    """Run the actions one after the other."""
    monitor = socket.socket(socket.AF_UNIX)
    connect(monitor, sys.argv[1])
    x, y = 512, 384

    def send(command, pause=0.03):
        monitor.sendall(command.encode() + b"\n")
        time.sleep(pause)

    for action in sys.argv[2:]:
        name, _, value = action.partition(":")
        if name == "wait":
            time.sleep(float(value))
        elif name == "at":
            x, y = map(int, value.split(","))
        elif name == "to":
            tx, ty = map(int, value.split(","))
            while (x, y) != (tx, ty):
                dx, dy = max(-2, min(2, tx - x)), max(-2, min(2, ty - y))
                send(f"mouse_move {dx} {dy}", 0.012)
                x, y = x + dx, y + dy
        elif name in ("click", "down", "up", "right"):
            if name != "up":
                send(f"mouse_button {4 if name == 'right' else 1}", 0.12)
            if name != "down":
                send("mouse_button 0", 0.12)
        elif name == "key":
            send(f"sendkey {value}", 0.12)
        elif name == "type":
            for char in value:
                key = NAMES.get(char, "shift-" + char.lower() if char.isupper() else char)
                send(f"sendkey {key} 30", 0.09)
        elif name == "shot":
            send(f"screendump {value}", 0.4)
    monitor.close()


main()
