#!/usr/bin/env python3
"""Summarize VALID/RAW/DEC records produced by xn297_capture."""

import argparse
import collections
import re
from pathlib import Path

VALID_RE = re.compile(
    r"VALID rate=(\S+) ch=(\d+)(?: pre=\S+)? AL=(\d+) len=(\d+) "
    r"scr=(\d+) enh=(\d+) pid=(\d+) noack=(\d+)"
)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("log", type=Path)
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()

    records = []
    current = None
    for line in args.log.read_text(errors="replace").splitlines():
        match = VALID_RE.search(line)
        if match:
            rate, channel, al, length, scr, enh, pid, noack = match.groups()
            current = {
                "rate": rate,
                "channel": int(channel),
                "al": int(al),
                "length": int(length),
                "scrambled": int(scr),
                "enhanced": int(enh),
                "pid": int(pid),
                "noack": int(noack),
                "raw": "",
                "decoded": "",
            }
            records.append(current)
        elif current is not None and "RAW " in line:
            current["raw"] = line.split("RAW ", 1)[1].strip()
        elif current is not None and "DEC " in line:
            current["decoded"] = line.split("DEC ", 1)[1].strip()

    groups = collections.defaultdict(list)
    for record in records:
        key = (
            record["rate"],
            record["channel"],
            record["al"],
            record["scrambled"],
            record["enhanced"],
        )
        groups[key].append(record)

    print(f"VALID candidates: {len(records)}")
    print(f"Groups: {len(groups)}")
    for key, items in sorted(
        groups.items(), key=lambda pair: (-len(pair[1]), pair[0])
    ):
        rate, channel, al, scrambled, enhanced = key
        unique = sorted({item["decoded"] for item in items})
        print(
            f"\ncount={len(items):4d} unique={len(unique):3d} "
            f"rate={rate} ch={channel} AL={al} scr={scrambled} enh={enhanced}"
        )
        for decoded in unique[:12]:
            print(f"  {decoded}")
        if len(unique) > 12:
            print(f"  ... {len(unique) - 12} more")

    if args.verbose:
        print("\nChronological records:")
        for index, record in enumerate(records, 1):
            print(
                f"{index:4d} {record['rate']:>3} ch={record['channel']:3d} "
                f"AL={record['al']} len={record['length']:2d} "
                f"scr={record['scrambled']} enh={record['enhanced']} "
                f"pid={record['pid']} noack={record['noack']} "
                f"DEC={record['decoded']} RAW={record['raw']}"
            )


if __name__ == "__main__":
    main()
