"""Verify the two wb_qa_motion fixtures using the first life after each start."""
import math
from pathlib import Path
import re
import sys

STARTS = {"ladder": (2116.212, 1879.691, 90.125), "shore": (2085.63, 1769.67, 97.61)}


def grade(lines):
    cases, actors = {}, {}
    for line in lines:
        if not any(k in line for k in ("MOTION start ", "MOVE TRACE ", "TRAP4 ",
                                       "death observed ", "PS REVIVE SEEN ")):
            continue
        t = float(line.split()[0])
        f = dict(re.findall(r"(\w+)=(\S+)", line))
        actor = f.get("actor", f.get("EntityId", "")).rstrip(".")
        if "MOTION start " in line:
            name = f["case"]
            if not actor or actor in actors or name in cases or name not in STARTS:
                raise ValueError("ambiguous motion fixture")
            start = tuple(map(float, f["pos"].strip("()").split(",")))
            if len(start) != 3 or not math.dist(start, STARTS[name]) <= 0.6:
                raise ValueError(f"{name} outside fixture at {start}")
            cases[name] = actors[actor] = dict(name=name, start=start, t=t)
            continue
        case = actors.get(actor)
        if not case or case.get("ended"):
            continue
        elapsed = t - case["t"]
        if (elapsed < 0 or elapsed > 60 or "death observed " in line or "PS REVIVE SEEN " in line
                or "TRAP4 kill " in line or ("MOVE TRACE " in line and float(f["health"]) <= 0)):
            case["ended"] = True
        elif "TRAP4 step " in line and float(f["dist"]) > 0:
            case["step"] = True
        elif "TRAP4 freed " in line and case.get("step") and float(f["moved"]) >= 2:
            case["freed"] = True
        elif ("MOVE TRACE " in line and f.get("kind") == "bot" and f.get("side") == "server"
              and f["grounded"] == "1" and f["swim"] == "0"):
            x, y, z = map(float, f["pos"].strip("()").split(","))
            if case["name"] == "ladder":
                reached = case.get("step") and math.dist((x, y), case["start"][:2]) >= 2
            else:
                reached = y < 1745 and z > 100  # inland beyond the observed loop
            if reached:
                case.setdefault("seconds", round(elapsed, 2))
        if "seconds" in case and (case["name"] == "shore" or case.get("freed")):
            case["passed"] = case["ended"] = True
    return {name: cases[name]["seconds"] if cases.get(name, {}).get("passed") else None
            for name in STARTS}


if __name__ == "__main__":
    failed = not sys.argv[1:]
    for folder in map(Path, sys.argv[1:]):
        with (folder / "Logs/server.bots.log").open(errors="replace") as log:
            result = grade(log)
        print(folder.name, "motion seconds", result)
        failed |= None in result.values()
    sys.exit(int(failed))
