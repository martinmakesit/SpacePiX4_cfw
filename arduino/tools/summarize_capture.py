#!/usr/bin/env python3
"""Summarize a SpacePi MITM console capture to help map the protocol.

Save the USB console output (e.g. with `pio device monitor -b 921600 | tee cap.log`
or the Arduino serial monitor's copy), then:

    python3 arduino/tools/summarize_capture.py cap.log

Prints, per direction and command: how many frames, payload lengths, and the
distinct payloads seen (most common first). Raw text from the MCU (debug
strings such as "L_Tar:...") is printed separately.

Standard library only.
"""
import collections
import re
import sys

LINE = re.compile(
    r"\[\s*(?P<s>\d+)\.(?P<ms>\d{3})\]\s+(?P<dir>D>M|M>D)\s+(?P<kind>[A-Z]{3})"
    r"(?:\s+cmd=(?P<cmd>[0-9A-F]{2}))?\s+n=(?P<n>\d+)\s+\|\s+(?P<hex>[0-9A-F ]*?)(?P<trunc>\s\.\.\.)?"
    r"(?:\s+\|\s+\"(?P<text>.*)\")?\s*$"
)


def main(path):
    frames = collections.defaultdict(collections.Counter)
    first_seen = {}
    raw_text = collections.defaultdict(list)
    bad = collections.Counter()

    with open(path, errors="replace") as f:
        for line in f:
            m = LINE.search(line)
            if not m:
                continue
            t = int(m["s"]) + int(m["ms"]) / 1000
            d, kind = m["dir"], m["kind"]
            if kind == "RAW":
                raw_text[d].append(m["text"] or "")
                continue
            if kind == "BAD":
                bad[d] += 1
                continue
            if kind not in ("FRM", "INJ", "MOD"):
                continue
            b = bytes.fromhex(m["hex"])
            if len(b) < 6:
                continue
            key = (d, b[3])
            payload = b[4:-2].hex(" ").upper()
            frames[key][payload] += 1
            first_seen.setdefault(key, t)

    if not frames:
        print("no frames found; check the baud rate (`status` on the console)")
    for (d, cmd), payloads in sorted(frames.items()):
        total = sum(payloads.values())
        lens = sorted({len(p.split()) if p else 0 for p in payloads})
        print(f"{d} cmd=0x{cmd:02X}  frames={total}  payload_len={lens}  first@{first_seen[(d, cmd)]:.3f}s")
        for p, c in payloads.most_common(12):
            print(f"    {c:6d} x  [{p}]")
        if len(payloads) > 12:
            print(f"    ... {len(payloads) - 12} more distinct payloads")
    for d, n in bad.items():
        print(f"{d}: {n} frames with bad CRC (wrong baud, noise, or a different framing)")
    for d, chunks in raw_text.items():
        text = "".join(chunks)
        print(f"\n{d} raw text ({len(text)} chars), first 600:")
        print(text[:600])


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
