"""Report A-B-A post assignments, not physical arrivals or proof of a stuck bot."""
import argparse
import json
import math
import re
from collections import deque
from pathlib import Path


def rotations(lines):
    history = {}
    count = 0
    repeats = []
    for line in lines:
        if "PATHTIME level-end" in line:
            break
        if " PS HOLD bot=" not in line:
            continue
        row = dict(re.findall(r"(\w+)=([^\s]+)", line))
        actor = row["bot"]
        reason = row.get("reason")
        if reason != "rotate":
            history.pop(actor, None)
        if reason not in ("start", "rotate") or not row.get("pos", "").startswith("("):
            history.pop(actor, None)
            continue
        now = float(line.split()[0])
        xy = tuple(map(float, row["pos"].strip("()").split(",")[:2]))
        posts = history.setdefault(actor, deque(maxlen=2))
        if posts and (posts[-1][1] != row["target"] or now < posts[-1][0]):
            posts.clear()
        if reason == "rotate":
            count += 1
        if len(posts) == 2:
            a, b = posts
            if (math.dist(a[2], b[2]) >= 6 and math.dist(b[2], xy) >= 6
                    and math.dist(a[2], xy) < 6):
                repeats.append(dict(actor=actor, target=row["target"], start=a[0], end=now))
        posts.append((now, row["target"], xy))
    return dict(rotations=count, returns=len(repeats), incidents=repeats)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    with parser.parse_args().trace.open(encoding="utf-8-sig", errors="replace") as stream:
        print(json.dumps(rotations(stream), indent=2))
