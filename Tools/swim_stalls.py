"""List first-level swimming stalls, including successful paths during each stall."""
import argparse
import json
import math
import re
from pathlib import Path


def stalls(lines):
    active = {}
    peak = 0

    def finish(actor):
        row = active.pop(actor, None)
        if row and row["end"] - row["start"] >= 10:
            yield row

    for line in lines:
        if "[WarsBots]" not in line:
            continue
        try:
            now = float(line.split()[0])
        except ValueError:
            continue
        if now < peak - 60 or "PATHTIME level-end" in line:
            break
        peak = max(now, peak)
        if not any(tag in line for tag in ("MOVE TRACE ", "PATHQUERY ", "SWIM DETOUR ")):
            continue
        fields = dict(re.findall(r"(\w+)=([^ ]+)", line.strip()))
        actor = fields.get("actor")
        if not actor:
            continue
        row = active.get(actor)
        if "MOVE TRACE " not in line:
            if row:
                if "PATHQUERY " in line and fields.get("result") == "ok":
                    row["paths_ok"] += 1
                if "SWIM DETOUR " in line:
                    row["attempts"] += 1
            continue
        if fields.get("kind") != "bot" or fields.get("side") != "server":
            continue
        if fields.get("swim") != "1" or float(fields["health"]) <= 0:
            yield from finish(actor)
            continue
        xy = tuple(map(float, fields["pos"].strip("()").split(",")[:2]))
        if row and (not 0 <= now-row["end"] <= 1 or math.dist(row["xy"], xy) >= 4):
            yield from finish(actor)
        if actor not in active:
            active[actor] = dict(actor=actor, start=now, xy=xy, paths_ok=0, attempts=0)
        active[actor]["end"] = now
    for actor in list(active):
        yield from finish(actor)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    with parser.parse_args().trace.open(encoding="utf-8-sig", errors="replace") as stream:
        print(json.dumps(list(stalls(stream)), indent=2))
