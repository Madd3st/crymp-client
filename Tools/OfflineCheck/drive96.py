"""Verify one Shore car journey per isolated run from its authoritative server log."""
import json
import re
import sys
from pathlib import Path


def grade(lines, mode):
    actor = car = start = stop = None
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
        if not actor:
            continue
        if action == "driving" and fields.get("actor") == actor and fields.get("boat") == "0":
            car, start = fields["vehicle"], float(t)
            result.update(status="no_stop", vehicle=car, planned=float(fields["remaining"]))
        if not car or fields.get("vehicle") != car:
            continue
        if action == "sample":
            x, y, z = map(float, fields["pos"].strip("()").split(","))
            if not result["samples"]:
                result["origin"] = [x, y, z]
            result["samples"] += 1
            result["last"] = [x, y, z]
        if fields.get("target") != "96":
            continue
        if action == "reverse":
            result["reverse"] += 1
        elif action == "stop":
            stop = fields["reason"]
            result.update(status="no_exit", reason=stop, left=float(fields["left"]))
        elif action == "detached" and fields.get("actor") == actor:
            result["seconds"] = round(float(t)-start, 2)
            origin = result.get("origin")
            if not origin or (origin[0]-1974)**2 + (origin[1]-1523)**2 > 25:
                result["status"] = "bad_start"
            elif stop == "arrived" and result["left"] <= 6 and fields.get("arrived") == "1" and fields.get("requested") == "1":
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
