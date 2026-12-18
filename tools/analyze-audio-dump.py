#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Find discontinuities in the audio sent to a headset.

Usage: analyze-audio-dump.py FILE      record FILE with XWPAD_DUMP_AUDIO=FILE
"""
import array
import struct
import sys

HEADER = struct.Struct("4d")  # time, buffered bytes, playing, packet size
THRESHOLD = 150


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with open(sys.argv[1], "rb") as f:
        data = f.read()
    offset, previous, was_playing, start = 0, [0, 0], False, None
    while offset + HEADER.size <= len(data):
        t, buffered, playing, size = HEADER.unpack_from(data, offset)
        size = int(size)
        offset += HEADER.size
        if offset + size > len(data):
            break
        pcm = array.array("h", data[offset : offset + size])
        offset += size
        channels = 2 if size == 1536 else 1
        start = t if start is None else start
        notes = []
        if bool(playing) != was_playing:
            notes.append("START" if playing else "STOP (buffer empty)")
            was_playing = bool(playing)
        for c in range(channels):
            x = pcm[c::channels]
            inside = max((abs(b - a) for a, b in zip(x, x[1:])), default=0)
            if abs(x[0] - previous[c]) > THRESHOLD:
                notes.append(f"jump between packets, channel {c}: {previous[c]} -> {x[0]}")
            if inside > THRESHOLD:
                notes.append(f"jump inside packet, channel {c}: {inside}")
            previous[c] = x[-1]
        if notes:
            level = max(map(abs, pcm), default=0)
            print(f"{t - start:8.3f}s buffer {buffered / size:4.1f} packets, level {level:5d}:", "; ".join(notes))


if __name__ == "__main__":
    main()
