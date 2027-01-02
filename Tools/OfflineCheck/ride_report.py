"""Summarise native driver and passenger outcomes from one server.bots.log per run."""
import argparse
import json
import re
from collections import Counter
from pathlib import Path


def report(lines, *, full_ps=False):
    trips, active, drivers = [], {}, {}
    orders = {}
    warmup = None
    restoring = False

    def clear_round():
        active.clear()
        drivers.clear()
        orders.clear()

    def forget(actor):
        trip = active.pop(actor, None)
        if trip and drivers.get(trip["vehicle"]) is trip:
            del drivers[trip["vehicle"]]

    for line in lines:
        if "Game reset: " in line:
            if "Game reset: removing " in line:
                restoring = False
                clear_round()
                continue
            reset = re.match(r"^([0-9.]+) \[WarsBots\] Game reset: restored \d+/\d+ bots", line)
            if not reset:
                continue
            # RestoreRoster can take several passes. Only the first starts a new round.
            retry = restoring
            restoring = "retrying the rest" in line
            if retry:
                continue
            # Use the same first-minute boundary as approach_report, only for full PS.
            when = float(reset[1])
            if full_ps and warmup is None and when < 60:
                warmup = dict(until=when, trips=trips)
                trips = []
            clear_round()
            continue
        if "EntityId=" in line:
            boundary = re.search(r"(?:death observed|PS REVIVE SEEN|Match participant removed) EntityId=(\d+)", line)
            if boundary:
                actor = boundary[1]
                forget(actor)
                orders.pop(actor, None)
                continue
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
        actor = fields.get("actor")
        if action in ("driving", "passenger"):
            # A bot can have only one boarding in progress, even after a missing detach.
            forget(actor)
            if action == "driving" and car in drivers:
                forget(drivers[car]["actor"])
            trip = dict(start=float(timestamp), actor=actor, vehicle=car,
                        role="passenger" if action == "passenger" else "boat" if fields["boat"] == "1" else "car",
                        planned=float(fields["remaining"]), brakes=0, reverses=0, outcome="incomplete")
            trips.append(trip)
            active[actor] = trip
            if action == "driving":
                drivers[car] = trip
            else:
                trip["driver"] = fields["driver"]
        elif action == "detached" and actor in active and active[actor]["vehicle"] == car:
            trip = active[actor]
            forget(actor)
            trip["seconds"] = round(float(timestamp)-trip["start"], 2)
            trip["target"] = fields["target"]
            if fields.get("arrived") == "1" and fields.get("requested") == "1":
                trip["outcome"] = "arrived"
            else:
                trip["outcome"] = "detached"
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
                trips=trips, warmup=warmup)


def report_run(run):
    manifest = run.parent / "match.json"
    meta = json.loads(manifest.read_text(encoding="utf-8-sig")) if manifest.is_file() else {}
    full_ps = meta.get("full") is True and meta.get("map", "").lower().startswith("ps/")
    with (run / "Logs/server.bots.log").open(encoding="utf-8", errors="replace") as log:
        return report(log, full_ps=full_ps)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", type=Path, nargs="+")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    reports = {}
    for run in args.runs:
        stats = report_run(run)
        reports[str(run)] = stats
        print(run.name, stats["outcomes"], "brakes", stats["brakes"], "reverses", stats["reverses"])
    if args.output:
        args.output.write_text(json.dumps(reports, indent=2), encoding="utf-8")
