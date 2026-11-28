#!/usr/bin/env python3
"""Dump TCA8418 linux,keymap from device-tree."""
import os
import struct

KEYNAMES = {
    1: "ESC", 2: "1", 3: "2", 4: "3", 5: "4", 6: "5", 7: "6", 8: "7", 9: "8",
    10: "9", 11: "0", 12: "MINUS", 13: "EQUAL", 14: "BACKSPACE", 15: "TAB",
    16: "Q", 17: "W", 18: "E", 19: "R", 20: "T", 21: "Y", 22: "U", 23: "I",
    24: "O", 25: "P", 26: "LEFTBRACE", 27: "RIGHTBRACE", 28: "ENTER",
    29: "LEFTCTRL", 30: "A", 31: "S", 32: "D", 33: "F", 34: "G", 35: "H",
    36: "J", 37: "K", 38: "L", 39: "SEMICOLON", 40: "APOSTROPHE", 41: "GRAVE",
    42: "LEFTSHIFT", 43: "BACKSLASH", 44: "Z", 45: "X", 46: "C", 47: "V",
    48: "B", 49: "N", 50: "M", 51: "COMMA", 52: "DOT", 53: "SLASH",
    54: "RIGHTSHIFT", 55: "KPASTERISK", 56: "LEFTALT", 57: "SPACE",
    58: "CAPSLOCK", 86: "102ND", 87: "F11", 88: "F12",
    97: "RIGHTCTRL", 100: "RIGHTALT", 103: "UP", 105: "LEFT", 106: "RIGHT",
    108: "DOWN", 111: "DELETE", 125: "LEFTMETA",
}


def dump_keymap(path):
    data = open(path, "rb").read()
    n = len(data) // 4
    print(f"=== {path} ({n} entries) ===")
    for i in range(n):
        v = struct.unpack(">I", data[i * 4 : (i + 1) * 4])[0]
        row = (v >> 24) & 0xFF
        col = (v >> 16) & 0xFF
        code = v & 0xFFFF
        name = KEYNAMES.get(code, f"?{code}")
        print(f"  r{row}c{col} -> {code:3d} KEY_{name}")


def main():
    base = "/proc/device-tree"
    for root, _dirs, files in os.walk(base):
        if "linux,keymap" not in files:
            continue
        if not any(x in root for x in ("tca", "0034", "keypad", "keyboard")):
            # still print nodes that look like keypads
            if "keypad,num-rows" not in files:
                continue
        print("NODE", root)
        for k in sorted(files):
            p = os.path.join(root, k)
            if k.startswith("linux,keymap"):
                dump_keymap(p)
            elif k in (
                "name",
                "compatible",
                "keypad,num-rows",
                "keypad,num-columns",
                "fn-button-code",
                "shift-button-code",
                "sym-button-code",
            ):
                raw = open(p, "rb").read().rstrip(b"\x00")
                if len(raw) == 4 and k.startswith("keypad"):
                    print(f"  {k}={struct.unpack('>I', raw)[0]}")
                else:
                    print(f"  {k}={raw!r}")


if __name__ == "__main__":
    main()
