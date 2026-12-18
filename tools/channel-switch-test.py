#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Switch the radio channel of a running xwpad and measure how long each controller stays silent.

Usage: channel-switch-test.py CHANNEL [SECONDS] [channel|csa]     csa announces the switch in the beacon
"""
import json
import socket
import sys
import time


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    channel = int(sys.argv[1])
    duration = float(sys.argv[2]) if len(sys.argv) > 2 else 15
    command = sys.argv[3] if len(sys.argv) > 3 else "channel"

    link = socket.create_connection(("127.0.0.1", 47820))
    lines = link.makefile()
    link.sendall(f"{command} {channel}\n".encode())
    switched = time.time()
    gap, back, current = {}, {}, None
    for line in lines:
        elapsed = time.time() - switched
        if elapsed > duration:
            break
        state = json.loads(line)
        current = state["radio"]["chan"]
        for pad in state["pads"]:
            controller, idle = pad["id"], pad["idle_ms"]
            gap[controller] = max(gap.get(controller, 0), idle)
            if pad["linked"] and idle < 50 < gap[controller]:
                back.setdefault(controller, elapsed)
    print("channel is now", current)
    for controller, ms in gap.items():
        print(f"{controller}: longest gap {ms:.0f} ms, back after {back.get(controller, float('nan')):.2f} s")


if __name__ == "__main__":
    main()
