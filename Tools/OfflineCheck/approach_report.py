"""Reproducible, observational approach report; never runs a game or archive code.

Definitions (version 1, fixed before examining the series' aggregate results):
* Unit: one actor EntityId / life / continuous capture assignment reconstructed by
  shore_episodes.assignments. Repeated same-target capture orders do not restart it.
* Approach: its first positive-health MOVE TRACE within 30 m (3-D) of PS CAPTURE
  dest, after assignment and after the last warm-up roster removal (or first order
  if there was no reset). Already near at assignment counts; re-entry does not.
* Enemy point: PS OWNER immediately before that sample is the other team.
  Unknown ownership is excluded. A separate nonfriendly cohort includes neutral
  points, because the lost historical script may have counted them as attacks.
* Enemy nearby / together: other living bots within 30 m (3-D) of the approaching
  fighter at that instant. Use only preceding samples, at most 1 game second old;
  death/removal/revive invalidates an older sample. Teams come from PS ORDER, not
  slots. Together means >=1 ally, not necessarily the designated pair. Enemy
  cohort is >=1 enemy; one_enemy is the historical comparison with exactly one.
* Taken / died: mutually exclusive first outcome before assignment/life ends:
  PS OWNER changes to this fighter's team, or a death event (including trace
  health<=0). Ownership is TEAM credit, not a personal capture. Switch, removal,
  unknown-life boundary, gap>1 s, or match end without either remain separate
  outcomes and stay in the percentage denominator. Never credit a later capture.
* Captures/hour: ALL PS OWNER transitions from a known different owner (including
  neutral) to team 1/2, divided by (last first-level trace stamp - warm-up reset),
  in game hours. Result comes only from server.log PS RESULT; no result => excluded
  entirely. Trace end approximates result time (usually subsecond uncertainty).
* Rally wait: PAIR RALLY state=wait to logged joined/stopped/gone, or first death,
  changed assignment, removal, replacement wait, or EOF. Unlogged ends are NOT
  inferred as gone. Duration is marker-to-marker elapsed game time, possibly
  including combat/door interruptions, not measured stationary time. Dead waiting
  fighters are unique actor/life deaths inside those intervals. Partner identity
  is absent from rally logs, so deaths of partners cannot be attributed.

Small unknown/stale neighbours can undercount support: missing evidence is never
filled with future positions. JSON contains approach/wait evidence lines and
quality counters. Rates are pooled counts/time; match ranges show variation.
Groups retain SHA, speed, flags, roster and mesh provenance. Speeds are not pooled
except the explicitly labelled historical six-match check. No causal inference or
numerical meaning of 'noticeably' is invented for the pre-series acceptance rule.

Usage: python -B Tools/OfflineCheck/approach_report.py <series-or-run> [...] --json out.json
Pass explicit series folders, not their common parent (which may contain live runs).
"""

import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
import statistics
import sys

import match_summary
import order_report
import shore_episodes

APPROACH_METRES = order_report.ARRIVE
NEAR_METRES = 30.0
FRESH_SECONDS = 1.0


def read_trace(lines):
    """Extend the shared reader only for rally markers and owner line numbers."""
    rallies, owner_lines = [], []

    def selected():
        for line_no, text in enumerate(lines, 1):
            if "PAIR RALLY " in text:
                f = order_report.fields(text)
                rallies.append(dict(t=float(text.split()[0]), line=line_no,
                                    actor=int(f["actor"]), target=int(f["target"]),
                                    state=f["state"], logged_waited=float(f["waited"])))
            if "PS OWNER " in text:
                owner_lines.append(line_no)
            # Keep original evidence line numbers but avoid materializing unrelated
            # path/intent/area messages in the shared general-purpose reader.
            keep = ("MOVE TRACE ", "PS ORDER team=", "death observed", "PS REVIVE SEEN ",
                    "Match participant removed ", "PS CAPTURE dest ", "PS OWNER ")
            yield text if any(tag in text for tag in keep) else text.partition(" ")[0] + "\n"

    data = order_report.parse(selected(), math.inf)
    for row, line in zip(data[6], owner_lines):
        row["line"] = line
    return data, [r for r in rallies if r["t"] <= data[7]]


def pct(n, total):
    return round(100 * n / total, 2) if total else None


def bucket(rows):
    outcomes = Counter(r["outcome"] for r in rows)
    return dict(n=len(rows), taken=outcomes["taken"], died=outcomes["death"],
                taken_pct=pct(outcomes["taken"], len(rows)), died_pct=pct(outcomes["death"], len(rows)),
                outcomes=dict(outcomes))


def cohorts(rows):
    result = {}
    for name, owner_only, one_only in (("enemy", True, False), ("one_enemy", True, True),
                                      ("nonfriendly_enemy", False, False),
                                      ("nonfriendly_one_enemy", False, True)):
        chosen = [r for r in rows if (not owner_only or r["enemy_owned"]) and
                  (r["enemies"] == 1 if one_only else r["enemies"] >= 1)]
        solo = [r for r in chosen if r["allies"] == 0]
        result[name] = dict(all=bucket(chosen), solo=bucket(solo),
                            together=bucket([r for r in chosen if r["allies"] >= 1]),
                            solo_pct=pct(len(solo), len(chosen)))
    return result


def wait_summary(waits):
    durations = [w["seconds"] for w in waits]
    deaths = {(w["actor"], w["life"]) for w in waits if w["outcome"] == "death"}
    return dict(count=len(waits), outcomes=dict(Counter(w["outcome"] for w in waits)),
                seconds_total=round(sum(durations), 2),
                seconds_median=round(statistics.median(durations), 2) if durations else None,
                seconds_p90=round(sorted(durations)[math.ceil(.9*len(durations))-1], 2) if durations else None,
                seconds_max=max(durations, default=None), dead_waiters=len(deaths))


def analyze(data, rallies):
    rows, events, numbers, _, goals, _, changes, high = data
    resets = [e for stream in events.values() for e in stream
              if e["tag"] == "Match participant removed" and e["t"] < 60]
    starts = [e["t"] for stream in events.values() for e in stream if e["tag"] == "PS ORDER team="]
    low = max(e["t"] for e in resets) if resets else min(starts, default=high)
    if high <= low or not goals or not rows or not changes:
        raise ValueError("Missing first-level time, destinations, ownership or movement evidence")
    attempts = shore_episodes.assignments(events, low, high)["attempts"]
    owners = defaultdict(list)
    for c in changes:
        owners[c["target"]].append(c)
    owner_keys = {k: [(c["t"], c["line"]) for c in cs] for k, cs in owners.items()}
    positions = {a: [(s.t, s.line) for s in ss] for a, ss in rows.items()}
    teams = {a: next((e["team"] for e in stream if e["tag"] == "PS ORDER team="), None)
             for a, stream in events.items()}
    boundaries = {a: [e for e in stream if e["tag"] in
                     ("death observed", "trace death", "Match participant removed", "PS REVIVE SEEN")]
                  for a, stream in events.items()}
    boundary_keys = {a: [(e["t"], e["line"]) for e in stream] for a, stream in boundaries.items()}
    quality = Counter()
    details = []
    for a in attempts:
        if a["role"] != "capture" or a["target"] not in goals:
            continue
        actor, target, team = a["actor"], a["target"], a["team"]
        stop_line = a["end_line"] or math.inf
        own_rows = rows.get(actor, [])
        first = bisect_right(positions.get(actor, []), (max(low, a["start"]), a["line"]))
        near = None
        for s in own_rows[first:]:
            if s.line >= stop_line:
                break
            if s.life == a["life"] and math.dist(s.pos, goals[target]) <= APPROACH_METRES:
                near = s
                break
        if near is None:
            continue
        key = (near.t, near.line)
        ix = bisect_right(owner_keys.get(target, []), key)-1
        owner = owners[target][ix]["owner"] if ix >= 0 else None
        if owner is None or owner < 0:
            quality["unknown_owner"] += 1
            continue
        if owner == team:
            quality["already_friendly"] += 1
            continue
        allies, enemies = [], []
        for other, samples in rows.items():
            if other == actor:
                continue
            i = bisect_right(positions[other], key)-1
            if i < 0:
                continue
            sample = samples[i]
            j = bisect_right(boundary_keys.get(other, []), key)-1
            if j >= 0 and boundaries[other][j]["line"] > sample.line:
                continue
            if near.t-sample.t > FRESH_SECONDS:
                quality["stale_neighbour_checks"] += 1
                continue
            if math.dist(sample.pos, near.pos) <= NEAR_METRES:
                if teams.get(other) not in (1, 2):
                    quality["nearby_unknown_team"] += 1
                else:
                    (allies if teams[other] == team else enemies).append(other)
        # A movement gap censors the observation; a later capture is not evidence
        # that the fighter remained in this life and approach throughout the gap.
        gap_end = next((x for x, y in zip(own_rows[first:], own_rows[first+1:])
                        if x.line >= near.line and y.line < stop_line and
                        y.t-x.t > FRESH_SECONDS), None)
        cutoff = min(stop_line, gap_end.line if gap_end else math.inf)
        outcome = "gap" if gap_end else a["outcome"]
        capture = next((c for c in owners[target][ix+1:] if c["owner"] == team and
                        c["previous"] >= 0 and c["line"] <= cutoff), None)
        if capture:
            outcome, end, end_line = "taken", capture["t"], capture["line"]
        else:
            end, end_line = (gap_end.t, gap_end.line) if gap_end else (a["end"] or high, a["end_line"])
        details.append(dict(actor=actor, bot=numbers.get(actor), life=a["life"], team=team, target=target,
                            t=near.t, line=near.line, owner=owner, enemy_owned=owner == 3-team,
                            allies=len(allies), enemies=len(enemies), ally_actors=allies, enemy_actors=enemies,
                            outcome=outcome, end=end, end_line=end_line, order_line=a["line"]))
    waits, unmatched = [], []
    for actor in sorted({r["actor"] for r in rallies}):
        stream = [(r["line"], "rally", r) for r in rallies if r["actor"] == actor and low <= r["t"] <= high]
        stream += [(e["line"], "event", e) for e in events.get(actor, [])]
        active = None
        life, assignment = 0, None

        def finish(outcome, t, line, logged=None):
            nonlocal active
            active.update(outcome=outcome, end=t, end_line=line,
                          seconds=round(t-active["t"], 2), logged_waited=logged)
            waits.append(active)
            active = None

        for line, kind, e in sorted(stream, key=lambda x: x[0]):
            if kind == "event":
                life = e["life"]
                if e["tag"] == "PS ORDER team=":
                    new = (e["target"], e["role"])
                    if active and (new != assignment or e["reason"] == "respawn"):
                        finish("switch", e["t"], line)
                    assignment = new
                elif active and e["tag"] in ("death observed", "trace death", "Match participant removed", "PS REVIVE SEEN"):
                    finish("death" if e["tag"] in ("death observed", "trace death") else "boundary", e["t"], line)
            elif e["state"] == "wait":
                if active:
                    finish("replacement", e["t"], line)
                active = dict(actor=actor, life=life, target=e["target"], t=e["t"], line=line)
            elif active:
                finish(e["state"], e["t"], line, e["logged_waited"])
            else:
                quality["orphan_rally_end"] += 1
                unmatched.append(e)
        if active:
            finish("open", high, None)
    captures = sum(low <= c["t"] <= high and c["previous"] >= 0 and c["owner"] in (1, 2)
                   and c["owner"] != c["previous"] for c in changes)
    return dict(window=[low, high], game_seconds=round(high-low, 3), captures=captures,
                captures_hour=round(captures*3600/(high-low), 2), cohorts=cohorts(details),
                waits=wait_summary(waits), quality=dict(quality), approaches=details, wait_details=waits,
                unmatched_rally_ends=unmatched)


def find_runs(paths):
    found = {}
    for path in paths:
        path = path.resolve()
        runs = [path] if path.name.startswith("run-") else sorted(path.glob("run-*"))
        if not runs:
            raise ValueError(f"No run-* folders in explicit input {path}")
        for run in runs:
            if not run.is_dir():
                continue
            found[str(run).casefold()] = run
    return list(found.values())


def inspect(run):
    result_path = run / "Logs/server.log"
    native = None
    if result_path.exists():
        with result_path.open(encoding="utf-8-sig", errors="replace") as stream:
            for line in stream:
                match = match_summary.NATIVE.search(line)
                if match:
                    if native is not None:
                        raise ValueError(f"Multiple PS RESULT markers: {result_path}")
                    native = match.group(0)
    if native is None:
        return dict(run=str(run), included=False, reason="no PS RESULT")
    state, label, hp = match_summary.result(dict(native=native), True)
    if state == "incomplete":
        raise ValueError(f"Invalid PS RESULT: {result_path}")
    metadata = run.parent / "match.json"
    if not metadata.exists():
        raise ValueError(f"Missing provenance {metadata}")
    cfg = json.loads(metadata.read_text(encoding="utf-8-sig"))
    candidates = [run/"Logs/server.bots.log", run/"LocalAppData/WarsBots/Logs/server.bots.log"]
    trace = next((p for p in candidates if p.exists() and p.stat().st_size), None)
    if trace is None:
        raise ValueError(f"No trace in either supported location: {run}")
    digest = hashlib.sha256()

    def lines():
        with trace.open("rb") as stream:
            for line in stream:
                digest.update(line)
                yield line.decode("utf-8-sig", errors="replace")

    stream = lines()
    data, rallies = read_trace(stream)
    for _ in stream:  # hash the entire file even when the shared reader stops at a new level
        pass
    r = analyze(data, rallies)
    sha = (cfg.get("ci") or {}).get("sha") or cfg.get("checkout")
    rally = cfg.get("settings", {}).get("wb_bot_pair_rally", "absent")
    profile = dict(sha=sha, speed=cfg.get("speed"), rally=str(rally), bots=cfg.get("bots"),
                   mesh=cfg.get("mesh"), initial_memory=cfg.get("initial_memory"),
                   settings={k: v for k, v in cfg.get("settings", {}).items()
                             if k not in ("sv_port", "wb_bot_pair_rally")},
                   server_sha256=cfg.get("server_sha256"), client_sha256=cfg.get("client_sha256"))
    return dict(run=str(run), included=True, trace=str(trace), trace_sha256=digest.hexdigest(),
                unused_trace_copies=[str(p) for p in candidates if p != trace and p.exists()],
                profile=profile, result=dict(native=native, state=state, label=label, hp=hp), **r)


def aggregate(reports):
    seconds = sum(r["game_seconds"] for r in reports)
    captures = sum(r["captures"] for r in reports)
    cs = cohorts([a for r in reports for a in r["approaches"]])
    spread = {}
    for name, getter in (("solo_pct", lambda r: r["cohorts"]["enemy"]["solo_pct"]),
                         ("taken_pct", lambda r: r["cohorts"]["enemy"]["all"]["taken_pct"]),
                         ("captures_hour", lambda r: r["captures_hour"])):
        vals = [getter(r) for r in reports if getter(r) is not None]
        spread[name] = [min(vals), max(vals)] if vals else None
    waits = wait_summary([dict(w, actor=(i, w["actor"]))
                          for i, r in enumerate(reports) for w in r["wait_details"]])
    return dict(matches=len(reports), game_seconds=round(seconds, 3), captures=captures,
                captures_hour=round(captures*3600/seconds, 2) if seconds else None,
                cohorts=cs, waits=waits,
                unmatched_rally_ends=dict(Counter(e["state"] for r in reports for e in r["unmatched_rally_ends"])),
                results=dict(Counter(r["result"]["native"] for r in reports)), ranges=spread)


def build_report(reports):
    groups = defaultdict(list)
    included = [r for r in reports if r["included"]]
    for r in included:
        groups[json.dumps(r["profile"], sort_keys=True)].append(r)
    grouped = [dict(profile=rs[0]["profile"], **aggregate(rs)) for rs in groups.values()]
    historical = [r for r in included if str(r["profile"]["sha"]).startswith("19458132")]
    comparisons = []
    for on in grouped:
        if on["profile"]["rally"] != "1":
            continue
        for off in grouped:
            if off["profile"]["rally"] != "0" or any(
                    on["profile"][k] != v for k, v in off["profile"].items() if k != "rally"):
                continue
            a, b = on["cohorts"]["enemy"], off["cohorts"]["enemy"]
            if any(x is None for x in (a["solo_pct"], b["solo_pct"], a["all"]["taken_pct"], b["all"]["taken_pct"])):
                continue
            comparisons.append(dict(sha=on["profile"]["sha"], speed=on["profile"]["speed"],
                on_matches=on["matches"], off_matches=off["matches"],
                solo_delta_pp=round(a["solo_pct"]-b["solo_pct"], 2),
                taken_delta_pp=round(a["all"]["taken_pct"]-b["all"]["taken_pct"], 2),
                captures_hour_delta=round(on["captures_hour"]-off["captures_hour"], 2),
                acceptance="unresolved: 'noticeably' has no numeric threshold; inspect match variation and sample size"))
    return dict(definition_version=1, reports=reports, groups=grouped,
                comparisons=comparisons,
                historical_mixed_speed_check=aggregate(historical) if historical else None)


def print_tables(report):
    print("Enemy-owned points, >=1 enemy within 30m of fighter. N/taken%/died%. All outcomes in denominator.")
    print("match / group | solo | together | solo% | taken% | captures/h | result")

    def row(label, r, result):
        c = r["cohorts"]["enemy"]
        def b(k):
            x = c[k]
            return f"{x['n']}/{x['taken_pct']}/{x['died_pct']}"
        print(f"{label} | {b('solo')} | {b('together')} | {c['solo_pct']} | "
              f"{c['all']['taken_pct']} | {r['captures_hour']} | {result}")
        w = r["waits"]
        print(f"  waits={w['count']} {w['outcomes']} duration s total/median/p90/max="
              f"{w['seconds_total']}/{w['seconds_median']}/{w['seconds_p90']}/{w['seconds_max']} dead={w['dead_waiters']}")

    for r in report["reports"]:
        label = "/".join(Path(r["run"]).parts[-2:])
        if r["included"]:
            row(label, r, r["result"]["native"])
        else:
            print(f"{label} EXCLUDED: {r['reason']}")
    for g in report["groups"]:
        p = g["profile"]
        row(f"GROUP {p['sha'][:8]} {p['speed']}x rally={p['rally']} n={g['matches']}", g, g["results"])
        print("  match ranges", g["ranges"])
        if g["unmatched_rally_ends"]:
            print("  unmatched rally end markers (after a previously closed interval):", g["unmatched_rally_ends"])
    for c in report["comparisons"]:
        print("SAME-PROFILE ON minus OFF", json.dumps(c, sort_keys=True))
    h = report["historical_mixed_speed_check"]
    if h:
        print("HISTORICAL check only (mixed 1x/8x); published together=301/58%/35%, solo=345/40%/55%")
        for name in ("one_enemy", "nonfriendly_one_enemy"):
            print(" ", name, json.dumps(h["cohorts"][name], sort_keys=True))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--json", type=Path, help="write detailed evidence and pooled groups")
    args = parser.parse_args(argv)
    try:
        reports = []
        for run in find_runs(args.paths):
            print(f"Reading {run.parent.name}/{run.name}", file=sys.stderr, flush=True)
            reports.append(inspect(run))
        result = build_report(reports)
        print_tables(result)
        if args.json:
            args.json.write_text(json.dumps(result, indent=2, ensure_ascii=False)+"\n", encoding="utf-8")
    except (OSError, ValueError, KeyError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
