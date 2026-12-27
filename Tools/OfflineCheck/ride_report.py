"""Summarise native driver and passenger outcomes from one server.bots.log per run."""
import argparse
import json
import re
from collections import Counter
from pathlib import Path


def report(lines):
    trips, active, drivers = [], {}, {}
    orders = {}
    for line in lines:
        if " PS ORDER " in line:
            order = dict(re.findall(r"(\w+)=(\S+)", line))
            if "bot" in order:
                orders[order["bot"]] = (float(line.split()[0]), order)
            continue
        if " RIDE " not in line:
            continue
        match = re.match(r"^([0-9.]+) .*? RIDE (\w+) (.*)", line)
        if not match:
            continue
        timestamp, action, raw = match.groups()
        fields = dict(re.findall(r"(\w+)=(\S+)", raw))
        car = fields.get("vehicle")
        key = (car, fields.get("actor"))
        if action in ("driving", "passenger"):
            trip = dict(start=float(timestamp), actor=key[1], vehicle=car,
                        role="passenger" if action == "passenger" else "boat" if fields["boat"] == "1" else "car",
                        planned=float(fields["remaining"]), brakes=0, reverses=0, outcome="incomplete")
            trips.append(trip)
            active[key] = trip
            if action == "driving":
                drivers[car] = trip
            else:
                trip["driver"] = fields["driver"]
        elif action == "detached" and key in active:
            trip = active.pop(key)
            trip["seconds"] = round(float(timestamp)-trip["start"], 2)
            trip["target"] = fields["target"]
            if fields.get("arrived") == "1" and fields.get("requested") == "1":
                trip["outcome"] = "arrived"
            else:
                trip["outcome"] = "detached"
            if drivers.get(car) is trip:
                del drivers[car]
        elif car in drivers:
            trip = drivers[car]
            if action == "brake":
                trip["brakes"] += 1
            elif action == "reverse":
                trip["reverses"] += 1
            elif action == "stop":
                trip.update(reason=fields["reason"], target=fields["target"], left=float(fields["left"]))
                if trip["reason"] == "invalid" and trip["actor"] in orders:
                    when, order = orders[trip["actor"]]
                    if trip["start"] <= when <= float(timestamp) and (
                            order.get("target") != trip["target"] or order.get("role") == "hold"):
                        trip["order_at_stop"] = dict(time=when, target=order.get("target"),
                                                     role=order.get("role"), reason=order.get("reason"))

    return dict(outcomes={role: dict(Counter(t["outcome"] for t in trips if t["role"] == role))
                          for role in ("car", "boat", "passenger")},
                brakes=sum(t["brakes"] for t in trips), reverses=sum(t["reverses"] for t in trips),
                trips=trips)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", type=Path, nargs="+")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    reports = {}
    for run in args.runs:
        with (run / "Logs/server.bots.log").open(errors="replace") as log:
            stats = report(log)
        reports[str(run)] = stats
        print(run.name, stats["outcomes"], "brakes", stats["brakes"], "reverses", stats["reverses"])
    if args.output:
        args.output.write_text(json.dumps(reports, indent=2), encoding="utf-8")
