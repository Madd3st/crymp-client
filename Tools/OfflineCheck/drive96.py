"""Verify one Shore vehicle journey per isolated run from its authoritative server log."""
import json
import re
import sys
from pathlib import Path


def grade(lines, mode):
    boat = mode == 5
    target, sx, sy = ("243", 2081, 1872) if boat else ("96", 1974, 1523)
    actor = car = start = stop = None
    pedestrian = hp = brake = None
    cleared = parked = passed = False
    result = dict(status="no_start", reverse=0, samples=0)
    for line in lines:
        event = re.search(r"^([0-9.]+) .*?\b(RANGE|RIDE) (\w+) (.*)", line)
        if not event:
            continue
        t, kind, action, data = event.groups()
        fields = dict(re.findall(r"(\w+)=([^ ]+)", data))
        if kind == "RANGE" and action == "start" and fields.get("mode") == str(mode):
            if actor is not None:
                return dict(result, status="restart")
            actor = fields["actor"]
            result.update(status="no_boarding", actor=actor)
        if kind == "RANGE" and action == "pedestrian":
            pedestrian, hp = fields["actor"], int(fields["hp"])
        if kind == "RANGE" and action == "parked":
            parked = fields["obstacle"] == "1245"
        if not actor:
            continue
        if action == "driving" and fields.get("actor") == actor and fields.get("boat") == str(int(boat)):
            car, start = fields["vehicle"], float(t)
            result.update(status="no_stop", vehicle=car, planned=float(fields["remaining"]))
        if not car or fields.get("vehicle") != car:
            continue
        if action == "brake" and fields["pedestrian"] == pedestrian:
            brake = float(t)
        if action == "clear" and fields["actor"] == pedestrian and brake is not None:
            result["gap"] = float(fields["gap"])
            cleared = int(fields["hp"]) == hp and hp > 0 and result["gap"] >= 3 and float(t)-brake >= 1
        if action == "obstacle":
            x, y, z = map(float, fields["pos"].strip("()").split(","))
            gap = float(fields["gap"])
            result["min_gap"] = min(result.get("min_gap", gap), gap)
            parked = parked and (x-1971)**2 + (y-1445)**2 < 4 and abs(z-100.35)<2
            if result.get("last") and result["last"][1] < y-6:
                passed = True
        if action == "sample":
            x, y, z = map(float, fields["pos"].strip("()").split(","))
            if not result["samples"]:
                result["origin"] = [x, y, z]
            result["samples"] += 1
            result["last"] = [x, y, z]
        if fields.get("target") != target:
            continue
        if action == "launch_turn":
            result["turn_seconds"] = round(float(t)-start, 2)
        if action == "reverse":
            result["reverse"] += 1
        elif action == "stop":
            stop = fields["reason"]
            result.update(status="no_exit", reason=stop, left=float(fields["left"]))
        elif action == "detached" and fields.get("actor") == actor:
            result["seconds"] = round(float(t)-start, 2)
            origin = result.get("origin")
            if not origin or (origin[0]-sx)**2 + (origin[1]-sy)**2 > 25:
                result["status"] = "bad_start"
            elif stop == "arrived" and result["left"] <= 6 and fields.get("arrived") == "1" and fields.get("requested") == "1":
                if boat and (result["planned"] < 75 or
                             (result["last"][0]-origin[0])**2 + (result["last"][1]-origin[1])**2 < 60**2):
                    result["status"] = "short_trip"
                elif mode == 3 and not cleared:
                    result["status"] = "unconfirmed_yield"
                elif mode == 4 and not (parked and passed and 3 <= result.get("min_gap", 0) <= 12):
                    result["status"] = "unconfirmed_bypass"
                else:
                    result["status"] = "pass"
            else:
                result["status"] = stop if stop and stop != "arrived" else "unconfirmed"
            break
    return result


if __name__ == "__main__":
    root = Path(sys.argv[1])
    receipt = json.loads((root / "match.json").read_text(encoding="utf-8-sig"))
    mode = int(receipt["settings"]["wb_qa_drive96"])
    rows = []
    for folder in sorted(root.glob("run-*")):
        with (folder / "Logs/server.bots.log").open(errors="replace") as log:
            row = dict(run=folder.name, **grade(log, mode))
        rows.append(row)
        print(row)
    (root / "drive96.json").write_text(json.dumps(rows, indent=2))
    sys.exit(0 if rows and all(r["status"] == "pass" for r in rows) else 1)
