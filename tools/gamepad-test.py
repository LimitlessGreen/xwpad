#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Rumble a virtual gamepad twice, then print its input events (Linux).

Usage: gamepad-test.py SECONDS [ID]     e.g. gamepad-test.py 10 a1b2
"""
import collections
import fcntl
import os
import re
import select
import struct
import sys
import time

EVIOCSFF = 0x40304580
EV_KEY, EV_ABS, EV_FF = 1, 3, 0x15
FF_RUMBLE = 0x50
EVENT = struct.Struct("qqHHi")


def find_device(controller_id):
    with open("/proc/bus/input/devices") as f:
        match = re.search(rf"Phys=xwpad/{controller_id}\n.*?(event\d+)", f.read(), re.S)
    if not match:
        sys.exit("no xwpad gamepad found")
    return "/dev/input/" + match.group(1)


def rumble(fd):
    effect = bytearray(48)
    struct.pack_into("<HhHHHHH", effect, 0, FF_RUMBLE, -1, 0, 0, 0, 500, 0)
    struct.pack_into("<HH", effect, 16, 0xC000, 0xC000)
    fcntl.ioctl(fd, EVIOCSFF, effect)
    effect_id = struct.unpack_from("<h", effect, 2)[0]
    for _ in range(2):
        os.write(fd, EVENT.pack(0, 0, EV_FF, effect_id, 1))
        time.sleep(1)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    fd = os.open(find_device(sys.argv[2] if len(sys.argv) > 2 else "[0-9a-f]+"), os.O_RDWR)
    rumble(fd)
    print("rumble sent, now press some buttons", flush=True)
    end = time.time() + float(sys.argv[1])
    axes = collections.Counter()
    while time.time() < end:
        if not select.select([fd], [], [], 0.5)[0]:
            continue
        for _, _, kind, code, value in EVENT.iter_unpack(os.read(fd, EVENT.size * 64)):
            if kind == EV_KEY:
                print("button", code, value, flush=True)
            elif kind == EV_ABS:
                axes[code] += 1
    print("axis events", dict(axes))


if __name__ == "__main__":
    main()
