"""Verify the two wb_qa_motion fixtures using the first life after each start."""
import argparse
import math
from pathlib import Path
import re
import sys

STARTS = {"ladder": (2116.212, 1879.691, 90.125), "shore": (2085.63, 1769.67, 97.61),
          "ladder14": (2116.25, 1882.14, 89.57), "ladder12": (2115.93, 1879.69, 90.12),
          "queue14": (2119.76, 1881.04, 90.125), "wait14": (2115.418, 1881.034, 90.125),
          "hull": (2087.774, 1895.64, 98.09)}
PRIMARY = {1: "ladder", 2: "ladder14", 3: "ladder12", 4: "queue14", 5: "wait14", 6: "hull"}
HULL_GOAL = (1968.99, 1535.72)


def hull_input(lines):
    """Diagnostic counters only. A physics frame is never proof of escape."""
    actor = None
    counts = dict(move_frames=0, zero_world=0, zero_request=0, turned_gt45=0,
                  living=0, still=0, stance_fallback=0)
    for line in lines:
        if not any(k in line for k in ("MOTION start ", "SWIM INPUT ", "SWIM STANCE ", "MOVE TRACE ",
                                       "death observed ", "PS REVIVE SEEN ", "TRAP4 kill ")):
            continue
        f = dict(re.findall(r"(\w+)=(\S+)", line))
        current = f.get("actor", f.get("EntityId", "")).rstrip(".")
        t = float(line.split()[0])
        if actor is None:
            if "MOTION start " in line and f["case"] == "hull":
                actor, start = current, t
                origin = tuple(map(float, f["pos"].strip("()").split(",")))
            continue
        if current != actor:
            continue
        if not 0 <= t - start <= 60 or any(k in line for k in ("death observed ", "PS REVIVE SEEN ", "TRAP4 kill ")):
            break
        if "MOVE TRACE " in line and f["side"] == "server" and f["kind"] == "bot":
            if float(f["health"]) <= 0:
                break
            pos = tuple(map(float, f["pos"].strip("()").split(",")))
            counts["last_s"] = round(t-start, 2)
            counts["gain_m"] = round(math.dist(origin[:2], HULL_GOAL)-math.dist(pos[:2], HULL_GOAL), 1)
        if "SWIM STANCE " in line:
            counts["stance_fallback"] += 1
        if "SWIM INPUT " not in line or f["move"] != "1":
            continue
        counts["move_frames"] += 1
        world, desired, request, actual = [tuple(map(float, f[k].strip("()").split(",")))
                                           for k in ("world", "desired", "request", "actual")]
        counts["zero_world"] += math.hypot(*world) == 0
        counts["zero_request"] += math.hypot(*request) == 0
        # Compare directions only when both inputs are measurable. The
        # living entity reports a previous step, so count it independently.
        scale = math.hypot(*world)*math.hypot(*desired)
        if scale and sum(a*b for a, b in zip(world, desired)) < math.sqrt(.5)*scale:
            counts["turned_gt45"] += 1
        if f["living"] == "1":
            counts["living"] += 1
            counts["still"] += math.hypot(*actual) < .05
    return counts if actor is not None else None


def grade(lines, mode=1):
    expected = (PRIMARY[mode], "shore")
    cases, actors = {}, {}
    for line in lines:
        if not any(k in line for k in ("MOTION start ", "MOVE TRACE ", "TRAP4 ", "SWIM DETOUR ",
                                       "death observed ", "PS REVIVE SEEN ")):
            continue
        t = float(line.split()[0])
        f = dict(re.findall(r"(\w+)=(\S+)", line))
        actor = f.get("actor", f.get("EntityId", "")).rstrip(".")
        if "MOTION start " in line:
            name = f["case"]
            if not actor or actor in actors or name in cases or name not in expected:
                raise ValueError("ambiguous motion fixture")
            start = tuple(map(float, f["pos"].strip("()").split(",")))
            # The #2 and #12 starts differ by 28 cm, below the old 60 cm tolerance.
            if len(start) != 3 or not math.dist(start, STARTS[name]) <= (.6 if name in ("shore", "hull") else .12):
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
        elif case["name"] == "hull":
            if "SWIM DETOUR " in line and f.get("found") == "1" and case.get("swimming"):
                case["detour"] = True
            if "MOVE TRACE " not in line or f.get("kind") != "bot" or f.get("side") != "server":
                continue
            if not 0 <= t - case.get("sample", case["t"]) <= 1:
                case["ended"] = True
                continue
            case["sample"] = t
            case["swimming"] = f.get("swim") == "1"
            pos = tuple(map(float, f["pos"].strip("()").split(",")))
            gain = math.dist(case["start"][:2], HULL_GOAL) - math.dist(pos[:2], HULL_GOAL)
            if case.get("detour") and gain >= 20:
                case.setdefault("clear", t)
                if t - case["clear"] >= 2:
                    case["seconds"] = round(elapsed, 2)
            else:
                case.pop("clear", None)
        elif "TRAP4 step " in line and float(f["dist"]) > 0:
            case["step"] = True
        elif "TRAP4 freed " in line and case.get("step") and float(f["moved"]) >= 2:
            case["freed"] = True
        elif (case["name"] in ("queue14", "wait14") and "MOVE TRACE " in line and f.get("kind") == "bot"
              and f.get("side") == "server"):
            pos = tuple(map(float, f["pos"].strip("()").split(",")))
            if (not abs(pos[2] - 90.125) <= .2 or f["swim"] != "0"
                    or not 0 <= t - case.get("sample", case["t"]) <= 1):
                case["ended"] = True
                continue
            case["sample"] = t
            if case["name"] == "wait14":
                # The original actor stood still outside the mesh for 3.25 s
                # before dropping. Require real inward motion and sustained support.
                if f["grounded"] != "1":
                    case["ended"] = True
                elif math.dist(pos[:2], (2115.418, 1880.70)) <= .18 and case["start"][1]-pos[1] >= .2:
                    case.setdefault("aligned", t)
                    if t-case["aligned"] >= 4:
                        case["seconds"] = round(elapsed, 2)
                else:
                    case.pop("aligned", None)
            elif f["grounded"] == "1":
                if math.dist(pos[:2], (2121.59, 1880.70)) <= .75:
                    case["at_slot"] = True
                if case.get("at_slot") and math.dist(pos[:2], (2117.6, 1880.62)) <= .75:
                    case["seconds"] = round(elapsed, 2)
        elif ("MOVE TRACE " in line and f.get("kind") == "bot" and f.get("side") == "server"
              and f["grounded"] == "1" and f["swim"] == "0"):
            x, y, z = map(float, f["pos"].strip("()").split(","))
            if case["name"] == PRIMARY[mode]:
                reached = case.get("step") and math.dist((x, y), case["start"][:2]) >= 2
            else:
                reached = y < 1745 and z > 100  # inland beyond the observed loop
            if reached:
                case.setdefault("seconds", round(elapsed, 2))
        if "seconds" in case and (case["name"] in ("shore", "queue14", "wait14", "hull") or case.get("freed")):
            case["passed"] = case["ended"] = True
    return {name: cases[name]["seconds"] if cases.get(name, {}).get("passed") else None
            for name in expected}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=PRIMARY, type=int, default=1)
    parser.add_argument("folders", type=Path, nargs="+")
    args = parser.parse_args()
    failed = False
    for folder in args.folders:
        try:
            with (folder / "Logs/server.bots.log").open(errors="replace") as log:
                result = grade(log, args.mode)
                if args.mode == 6:
                    log.seek(0)
                    print(folder.name, "hull diagnostics", hull_input(log))
        except (OSError, ValueError, KeyError) as error:
            print(folder.name, "invalid motion run", error)
            failed = True
            continue
        print(folder.name, "motion seconds", result)
        failed |= None in result.values()
    sys.exit(int(failed))
