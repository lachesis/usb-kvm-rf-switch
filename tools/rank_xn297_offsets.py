#!/usr/bin/env python3
"""Rank alignment candidates by repetition, rejecting isolated CRC coincidences."""

import argparse
import collections
import re
from pathlib import Path

FRAME_RE = re.compile(
    r"frame=(\d+): (?:PRAW|BAD) rate=(\S+) ch=(\d+)(?: pre=(\S+))? "
    r"count=(\d+) RAW ([0-9A-Fa-f]{64})"
)
CANDIDATE_RE = re.compile(
    r"frame=(\d+) base=(\S+) dir=(\S+) offset=(\d+) AL=(\d+) "
    r"len=(\d+) scr=(\d+) enh=(\d+) pid=(\d+) noack=(\d+) DEC=([0-9A-Fa-f]+)"
)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("offsets", type=Path)
    parser.add_argument("--min-count", type=int, default=2)
    parser.add_argument("--max-length", type=int, default=32)
    args = parser.parse_args()

    frames = {}
    candidates = []
    current = None
    seen = set()
    for line in args.offsets.read_text(errors="replace").splitlines():
        frame_match = FRAME_RE.search(line)
        if frame_match:
            frame, rate, channel, preamble, count, raw = frame_match.groups()
            current = {
                "frame": int(frame),
                "rate": rate,
                "channel": int(channel),
                "preamble": preamble or "?",
                "count": int(count),
                "raw": raw.upper(),
            }
            frames[current["frame"]] = current
            continue

        match = CANDIDATE_RE.search(line)
        if not match or current is None:
            continue
        (
            frame,
            base,
            direction,
            offset,
            al,
            length,
            scr,
            enh,
            pid,
            noack,
            decoded,
        ) = match.groups()
        offset = int(offset)
        if offset == 0:
            direction = "none"
        record = {
            **current,
            "base": base,
            "direction": direction,
            "offset": offset,
            "al": int(al),
            "length": int(length),
            "scr": int(scr),
            "enh": int(enh),
            "pid": int(pid),
            "noack": int(noack),
            "decoded": decoded.upper(),
        }
        identity = (
            record["frame"], base, direction, offset, al, length,
            scr, enh, pid, noack, decoded,
        )
        if identity in seen:
            continue
        seen.add(identity)
        if record["length"] <= args.max_length:
            candidates.append(record)

    print(f"Frames parsed: {len(frames)}")
    print(f"Unique candidates (length <= {args.max_length}): {len(candidates)}")

    transformations = collections.Counter(
        (item["base"], item["direction"], item["offset"]) for item in candidates
    )
    print("\nTop transformations:")
    for key, count in transformations.most_common(20):
        print(f"  {count:4d} {key}")

    groups = collections.defaultdict(list)
    for item in candidates:
        address = item["decoded"][: item["al"] * 2]
        key = (
            item["rate"], item["channel"], item["preamble"],
            item["base"], item["direction"], item["offset"],
            item["al"], item["scr"], item["enh"], address,
        )
        groups[key].append(item)

    ranked = sorted(groups.items(), key=lambda pair: (-len(pair[1]), pair[0]))
    print("\nRepeated rate/channel/framing/address groups:")
    shown = 0
    for key, items in ranked:
        if len(items) < args.min_count:
            continue
        rate, channel, preamble, base, direction, offset, al, scr, enh, address = key
        payloads = sorted({item["decoded"][al * 2 :] for item in items})
        raw_frames = sorted({item["frame"] for item in items})
        print(
            f"\ncount={len(items)} frames={raw_frames} rate={rate} ch={channel} "
            f"pre={preamble} base={base} dir={direction} off={offset} "
            f"AL={al} scr={scr} enh={enh} address={address}"
        )
        print(f"  unique payloads={len(payloads)}")
        for payload in payloads[:12]:
            print(f"    {payload}")
        shown += 1
        if shown >= 50:
            break
    if shown == 0:
        print("  none")


if __name__ == "__main__":
    main()
