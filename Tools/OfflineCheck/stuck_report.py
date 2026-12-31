"""Streaming, read-only UNSTICK audit. Times are game seconds, not wall time.

Usage: python -B Tools/OfflineCheck/stuck_report.py MATCH_OR_RUN [...] --json
Accepts series folders, run folders, or server.bots.log files; deduplicates paths.
Sites reproduce stuck_sites.py: first observed anchor, XY <12 m, |dz| <5 m.
Input paths are sorted to make this order-dependent partition reproducible.
No collision geometry is present in these logs: signatures are NOT root causes.
"""
import argparse
from collections import Counter, defaultdict, deque
import hashlib
import json
import math
from pathlib import Path
import re
import sys
import struct
import time

FIELD = re.compile(r"(\w+)=(\([^)]+\)|[^\s]+)")
ACTOR = re.compile(r"\b(?:actor|EntityId|bot)=(\d+)")
NUMBER = re.compile(r"#(\d+)\b")
POS = re.compile(r"\bpos=\(([^)]+)\)")
SPEED = re.compile(r"\bspeed=([-\d.]+)")
HEALTH = re.compile(r"\bhealth=([-\d.]+)")
TAGS = ("UNSTICK ", "MOVE DECISION ", "PATHQUERY ", "PS ORDER ",
        "PS AREA ", "LADDER ", "JUMP LINK ", "LINK ", "BOT ACTION: JUMP ",
        "ACTION REFUSED: ", "TRAP RECOVERY ", "TRAP4 ", "MOTOR ", "MOTOR HIT ",
        "HQ TANK ", "LAUNCHER hunt ", "RIDE ", "ORDER RETRY ", "ORDER CONFINED ",
        "PS DOOR ", "LOOK TRACE ", "death observed ", "PS REVIVE SEEN ", "Match participant removed ")
STATE_TAGS = ("MOVE DECISION", "PATHQUERY", "PS ORDER", "HQ TANK", "LAUNCHER hunt")


def xyz(value):
    p = tuple(map(float, value.strip("()").split(",")))
    if len(p) != 3 or not all(map(math.isfinite, p)):
        raise ValueError(f"invalid position: {value}")
    return p


def xy(a, b):
    return math.hypot(a[0]-b[0], a[1]-b[1])


def same_site(a, b):
    return xy(a, b) < 12 and abs(a[2]-b[2]) < 5


def fields(text):
    return {k: v.rstrip(".") for k, v in FIELD.findall(text)}


def event(n, t, text, life, tag):
    return dict(line=n, t=t, life=life, tag=tag, fields=fields(text), text=text.rstrip())


def union_seconds(intervals):
    end = -math.inf
    total = 0.
    for a, b in sorted(intervals):
        if b > a:
            total += max(0., b-max(a, end))
            end = max(end, b)
    return total


def discover(inputs):
    files = set()
    for item in inputs:
        p = Path(item).resolve()
        if p.is_file():
            candidates = [p]
        elif (p / "Logs/server.bots.log").is_file():
            candidates = [p / "Logs/server.bots.log"]
        else:
            candidates = sorted(p.glob("run-*/Logs/server.bots.log"))
        if not candidates:
            raise ValueError(f"no server.bots.log in {p}")
        files.update(c.resolve() for c in candidates)
    return sorted(files, key=lambda p: str(p).casefold())


def scan(lines, run="test"):
    """One forward pass. Only ten seconds of history and 60 s follow-up per alarm."""
    history = defaultdict(deque)
    latest = defaultdict(dict)
    pending = defaultdict(list)
    current = {}
    residence = defaultdict(list)
    life = Counter()
    dead = set()
    stops = []
    live = defaultdict(float)
    last_trace = {}
    last_seen = {}
    counts = Counter()
    peak = 0.
    warnings = []

    def boundary(actor, t, n, reason):
        if actor in dead:
            return
        for s in pending[actor]:
            if s["life"] == life[actor] and "life_end" not in s:
                s["life_end"] = dict(t=t, line=n, reason=reason)
        for s in residence[actor]:
            s['residence'].update(end=t, end_line=n, kind=reason)
        residence[actor].clear()
        dead.add(actor)
        life[actor] += 1
        history[actor].clear()
        latest[actor].clear()
        last_trace.pop(actor, None)
        last_seen.pop(actor, None)

    for n, text in enumerate(lines, 1):
        stamp, sep, msg = text.partition(" ")
        if not sep:
            continue
        try:
            t = float(stamp)
        except ValueError:
            continue
        if not math.isfinite(t):
            continue
        if peak > 600 and t < peak-60:
            warnings.append(f"time reset at line {n}; later level excluded")
            break
        peak = max(peak, t)
        is_trace = "MOVE TRACE " in msg
        tag = "MOVE TRACE" if is_trace else next((v.strip() for v in TAGS if v in msg), None)
        if not tag:
            continue
        am = ACTOR.search(msg)
        if not am:
            continue
        actor = int(am[1])
        if is_trace and "kind=bot " not in msg:
            continue
        if tag in ("death observed", "Match participant removed"):
            boundary(actor, t, n, tag)
        elif tag == "PS REVIVE SEEN":
            # A wave may be duplicated. A revive while alive closes the old life;
            # initial creation with no trace does not manufacture another life.
            if actor not in dead and actor in last_seen and t > last_seen[actor]:
                boundary(actor, t, n, "revive without death row")
            dead.discard(actor)
        if is_trace:
            pm, sm, hm = POS.search(msg), SPEED.search(msg), HEALTH.search(msg)
            if not (pm and sm and hm):
                warnings.append(f"incomplete MOVE TRACE line {n}")
                continue
            if float(hm[1]) <= 0:
                boundary(actor, t, n, "trace health<=0")
                continue
            if actor in dead:
                dead.discard(actor)
            p, speed = xyz(pm[1]), float(sm[1])
            old = last_trace.get(actor)
            if old and 0 <= t-old[0] <= 1:
                live[actor] += t-old[0]
            last_trace[actor] = (t, p)
            last_seen[actor] = t
            current[actor] = (t, p, speed, life[actor])
            kept=[]
            for s in residence[actor]:
                interval=s['residence']
                if t-interval['last']>1:
                    interval.update(end=interval['last'],end_line=n,kind='trace_gap')
                elif not same_site(p,s['pos']):
                    interval.update(end=t,end_line=n,kind='left_place')
                else:
                    interval['last']=t
                    kept.append(s)
            residence[actor]=kept
        counts[tag] += 1
        row = event(n, t, text, life[actor], tag)
        q = history[actor]
        while q and q[0]["t"] < t-10:
            q.popleft()
        # All states are change logs; retain their age explicitly, not just 10 s.
        if tag in STATE_TAGS:
            latest[actor][tag] = row
        pending[actor] = [s for s in pending[actor] if t <= s["t"]+60 and s["life"] == life[actor]]
        for s in pending[actor]:
            s["post"].append(row)
        if "UNSTICK step=sprint " in msg:
            f = row["fields"]
            if not all(k in f for k in ("pos", "corner", "stuckFor")):
                warnings.append(f"incomplete sprint line {n}")
                continue
            p = xyz(f["pos"])
            neighbours = []
            for other, (ot, op, os, olife) in current.items():
                if other != actor and other not in dead and 0 <= t-ot <= .5 and xy(op, p)<5 and abs(op[2]-p[2])<2:
                    neighbours.append(dict(actor=other, age=round(t-ot, 3), pos=op, speed=os, distance=round(xy(op, p), 3)))
            stop = dict(run=run, actor=actor, life=life[actor], line=n, t=t, pos=p,
                        corner=xyz(f["corner"]), alarm=row, pre=list(q), post=[],
                        state=dict(latest[actor]), neighbours=neighbours,
                        residence=dict(start=max(0,t-float(f['stuckFor'])),last=t))
            nm = NUMBER.search(text)
            stop["slot"] = int(nm[1]) if nm else None
            stops.append(stop)
            pending[actor].append(stop)
            residence[actor].append(stop)
        q.append(row)
    for rows in residence.values():
        for s in rows:
            interval=s['residence']
            interval.update(end=interval['last'],end_line=None,kind='eof')
    return dict(stops=stops, live_seconds=sum(live.values()), end=peak,
                counts=dict(counts), warnings=warnings)


def brief(row):
    return {k: row[k] for k in ("line", "t", "text")}


def summarize_stop(s, end):
    f = s["alarm"]["fields"]
    pre = [r for r in s["pre"] if r["life"] == s["life"]]
    post = s["post"]
    moves = [r for r in pre if r["tag"] == "MOVE TRACE"]
    recent = [r for r in moves if r["t"] >= s["t"]-3]
    speeds = [float(r["fields"]["speed"]) for r in moves]
    signals = []
    if int(f.get("allies5m", 0)) == 0:
        signals.append("no_stuck_ally_5m")
    if not s["neighbours"]:
        signals.append("no_sampled_bot_5m")
    remaining = float(f.get("remaining", "inf"))
    if remaining <= 3:
        signals.append("short_final_leg")
    if xy(s["pos"], s["corner"]) > .1:
        grade = (s["corner"][2]-s["pos"][2])/xy(s["pos"], s["corner"])
        if grade > .5:
            signals.append("uphill_corner_grade_gt_0.5")
        if grade < -.5:
            signals.append("downhill_corner_grade_lt_minus_0.5")
    else:
        grade = None
    if len(recent)>=6:
        points = [xyz(r["fields"]["pos"]) for r in recent]
        diameter = max(xy(a,b) for a in points for b in points)
        median_speed = sorted(float(r["fields"]["speed"]) for r in recent)[len(recent)//2]
        if diameter <= 3 and median_speed >= 1:
            signals.append("local_oscillation_with_body_speed")
    else:
        diameter = median_speed = None
    if any("LADDER" in r["tag"] for r in pre):
        signals.append("ladder_event_pre10")
    if any("queue" in r["text"].lower() and "LADDER" in r["tag"] for r in pre):
        signals.append("ladder_queue_pre10")
    if any("JUMP" in r["tag"] for r in pre):
        signals.append("jump_event_pre10")
    # Distinguish an explicit exit in the sprint step from a durable outcome.
    terminal = None
    first_step_exit = False
    step = "sprint"
    for r in post:
        text = r["text"]
        if r["tag"] == "UNSTICK":
            if "UNSTICK step=sprint " in text:
                terminal = dict(kind="restarted", **brief(r))
                break
            if any(k in text for k in ("UNSTICK exit ", "UNSTICK failed ", "UNSTICK abort ")):
                kind = "exit" if "UNSTICK exit " in text else "failed" if "UNSTICK failed " in text else "abort"
                terminal = dict(kind=kind, **brief(r))
                first_step_exit = kind == "exit" and step == "sprint"
                break
            if "step" in r["fields"]:
                step = r["fields"]["step"]
    if terminal is None:
        edge = s.get("life_end")
        last = max([s["t"]]+[r["t"] for r in post])
        terminal = dict(kind="censored_life" if edge else "censored", t=edge["t"] if edge else min(end, last))
    stop_time = terminal["t"]
    # Close a measured interval only at a trace. A missing command row cannot
    # justify labelling an entire silent sixty-second gap as active recovery.
    observed_end = stop_time if not terminal["kind"].startswith("censored") else max(
        [s["t"]]+[r["t"] for r in post if r["tag"] == "UNSTICK"])
    boundary_t = s.get("life_end", {}).get("t", end)
    horizon = min(s["t"]+60, boundary_t, end)
    post_moves = [r for r in post if r["tag"] == "MOVE TRACE" and r["t"]<=horizon]
    continuous=post_moves and post_moves[0]['t']-s['t']<=1 and all(
        0<=b['t']-a['t']<=1 for a,b in zip(post_moves,post_moves[1:]))
    complete_60 = (horizon >= s["t"]+60 and continuous and
                   post_moves[-1]["t"] >= s["t"]+59.5)
    departure = next((r for r in post_moves if not same_site(xyz(r["fields"]["pos"]),s["pos"])), None)
    decisions = s["state"].get("MOVE DECISION")
    if decisions and decisions["fields"].get("move") == "0":
        signals.append("last_logged_decision_move0_age_requires_review")
    # Evidence does not distinguish baked clearance, motor avoidance and
    # controller response. Never promote spatial coincidence to a root cause.
    classification = dict(cause="other_unresolved", confidence="unknown",
                          candidates=["mesh_body_clearance", "movement_or_corner_execution"])
    if "short_final_leg" in signals:
        classification["candidates"] = ["inaccessible_or_occupied_goal", "final_leg_execution"]
    if "ladder_event_pre10" in signals:
        classification["candidates"].append("link_execution")
    if s["neighbours"]:
        classification["candidates"].append("crowding")
    prior_exit=next((r for r in reversed(pre) if 'UNSTICK exit ' in r['text']),None)
    if prior_exit and 0<=s['t']-prior_exit['t']<=.3 and float(f['stuckFor'])>=3:
        signals.append('rearm_within_0.3s_of_exit')
        classification.update(cause='other_recovery_rearm',confidence='confirmed_alarm_mechanism',
                              physical_cause='unknown',
                              scope='retained sensor age starts another alarm; does not explain the initial obstruction')
    jumps = [r for r in moves if r["fields"].get("jump") == "1" or r["fields"].get("land") == "1"]
    edge_changes={key: sum(max(0,int(b['fields'].get(key,0))-int(a['fields'].get(key,0)))
                          for a,b in zip(moves,moves[1:])) for key in ('jumpEdges','landEdges')}
    # Compact but complete ten-second trace: physical samples + all diagnostic
    # events; state rows older than the window are separately labelled with age.
    timeline = []
    keep = ("pos", "speed", "vel", "jump", "land", "jumpEdges", "landEdges", "jumpTime", "landTime", "grounded", "health")
    for r in pre:
        if r["tag"] == "MOVE TRACE":
            timeline.append(dict(line=r["line"], t=r["t"], **{k:r["fields"][k] for k in keep if k in r["fields"]}))
        elif r["tag"] != "LOOK TRACE":
            timeline.append(brief(r))
    evidence = []
    query = s["state"].get("PATHQUERY")
    if query:
        evidence.append(brief(query))
    if recent:
        evidence.append(brief(recent[-1]))
    evidence.append(brief(s["alarm"]))
    return dict(run=s["run"], actor=s["actor"], life=s["life"], slot=s["slot"],
                line=s["line"], t=s["t"], pos=s["pos"], corner=s["corner"], remaining=remaining,
                stuck_for=float(f["stuckFor"]), allies5m=int(f.get("allies5m",0)),
                neighbours=s["neighbours"], grade=grade, classification=classification, signatures=signals,
                pre10=dict(sample_count=len(moves), span=moves[-1]["t"]-moves[0]["t"] if moves else 0,
                           speed_range=[min(speeds),max(speeds)] if speeds else None,
                           last3_diameter_xy=diameter, last3_median_speed=median_speed,
                           edge_changes=edge_changes,
                           jump_land_sample_lines=[r["line"] for r in jumps], timeline=timeline),
                state={k:dict(**brief(v), age=round(s["t"]-v["t"],3)) for k,v in s["state"].items()},
                terminal=terminal, first_step_exit=first_step_exit, complete_60=bool(complete_60),
                departure_line=departure["line"] if departure else None,
                departure_seconds=round(departure["t"]-s["t"],3) if departure else None,
                measured_interval=[max(0,s["t"]-float(f["stuckFor"])),observed_end],
                residence={k:v for k,v in s['residence'].items() if k!='last'},
                previous_exit=brief(prior_exit) if prior_exit else None,evidence=evidence)


def aggregate(stops):
    signatures = Counter(v for s in stops for v in s["signatures"])
    intervals = defaultdict(list)
    recovery = defaultdict(list)
    residence = defaultdict(list)
    for s in stops:
        key=(s["run"],s["actor"],s["life"])
        intervals[key].append(s["measured_interval"])
        recovery[key].append((s["t"],s["measured_interval"][1]))
        residence[key].append((s['residence']['start'],s['residence']['end']))
    goals=Counter()
    context=Counter()
    sequences=defaultdict(list)
    for s in stops:
        sequences[(s['run'],s['actor'],s['site'])].append(s['t'])
        query=fields(s.get('state',{}).get('PATHQUERY',{}).get('text',''))
        if query.get('goal'):
            goals[query['goal']]+=1
        if query.get('blocks')=='0':
            context['query_without_local_bans']+=1
        if 'HQ TANK approach ' in s.get('state',{}).get('HQ TANK',{}).get('text',''):
            context['last_hq_state_approach']+=1
        if 'LAUNCHER hunt ' in s.get('state',{}).get('LAUNCHER hunt',{}).get('text',''):
            context['hunt_mark_in_same_life_not_necessarily_still_active']+=1
        for key in ('jumpEdges','landEdges'):
            if s['pre10']['edge_changes'][key]>0:
                context[f'pre10_{key}_changed']+=1
        for tag in ('LADDER ','LINK ','PS DOOR '):
            if any(tag in v.get('text','') for v in s['pre10']['timeline']):
                context['pre10_'+tag.strip().replace(' ','_')]+=1
    recurrent_sequences=alarms_in_sequences=0
    for stamps in sequences.values():
        length=0
        previous=-math.inf
        for stamp in sorted(stamps)+[math.inf]:
            if stamp-previous>60:
                if length>1:
                    recurrent_sequences+=1
                    alarms_in_sequences+=length
                length=0
            length+=1
            previous=stamp
    return dict(stops=len(stops), runs=len({s["run"] for s in stops}),
                bots=len({(s["run"],s["actor"]) for s in stops}),
                classes=dict(Counter(s["classification"]["cause"] for s in stops)),
                signatures=dict(signatures), terminals=dict(Counter(s["terminal"]["kind"] for s in stops)),
                contexts=dict(context),path_goal_histogram=dict(goals.most_common()),
                first_step_exits=sum(s["first_step_exit"] for s in stops),
                recurrence_within60=sum(s["recurs60"] for s in stops),
                recurrence_same_life_within60=sum(s["recurs60_same_life"] for s in stops),
                recurrent_sequences=recurrent_sequences,alarms_in_recurrent_sequences=alarms_in_sequences,
                first_step_exit_then_recurrence=sum(s["first_step_exit"] and s["recurs60"] for s in stops),
                first_step_exit_no_recurrence_observed60=sum(s["first_step_exit"] and not s["recurs60"] and s["complete_60"] for s in stops),
                first_step_exit_followup_censored=sum(s["first_step_exit"] and not s["recurs60"] and not s["complete_60"] for s in stops),
                measured_stall_seconds=round(sum(union_seconds(v) for v in intervals.values()),3),
                measured_recovery_seconds=round(sum(union_seconds(v) for v in recovery.values()),3),
                place_residence_seconds=round(sum(union_seconds(v) for v in residence.values()),3),
                residence_endings=dict(Counter(s['residence']['kind'] for s in stops)),
                censored_chains=sum(s["terminal"]["kind"].startswith("censored") for s in stops))


def attribute_seconds(stops, interval):
    """Disjoint attribution to the earliest starting alarm when sites overlap."""
    groups=defaultdict(list)
    totals=defaultdict(float)
    for s in stops:
        a,b=interval(s)
        groups[(s['run'],s['actor'],s['life'])].append((a,b,s['line'],s['site']))
    for rows in groups.values():
        covered=-math.inf
        for a,b,_,site in sorted(rows):
            if b>a:
                totals[site]+=max(0,b-max(a,covered))
                covered=max(covered,b)
    return totals


def inspect_mesh(directory):
    """Inspect MSET v1 metadata only; this does not contain collision geometry."""
    directory=Path(directory)
    mesh=directory/'Shore.navmesh'
    if not mesh.is_file():
        return dict(status='unavailable')
    data=mesh.read_bytes()
    magic,version,tiles=struct.unpack_from('<3i',data)
    if magic!=0x4D534554 or version!=1 or tiles<=0:
        raise ValueError('expected MSET v1 Shore mesh')
    offset=40
    params=Counter()
    embedded_links=0
    for _ in range(tiles):
        _,size=struct.unpack_from('<Ii',data,offset)
        offset+=8
        if size<100 or offset+size>len(data):
            raise ValueError('truncated Shore mesh tile')
        header=struct.unpack_from('<15i10f',data,offset)
        params[tuple(round(v,5) for v in header[15:18])]+=1
        embedded_links+=header[13]
        offset+=size
    if offset!=len(data):
        raise ValueError('unexpected Shore mesh length')
    links=[]
    for row in (directory/'Shore.links.txt').read_text(encoding='utf-8-sig').splitlines():
        values=row.split()
        if not values or values[0].startswith('#'):
            continue
        links.append(dict(start=list(map(float,values[:3])),end=list(map(float,values[3:6])),
                          bidirectional=bool(int(values[6])),kind=values[7]))
    hashes={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in
            (directory/f'Shore.{suffix}' for suffix in ('navmesh','links.txt','spots.txt','manifest.json'))}
    return dict(status='inspected',directory=str(directory),sha256=hashes,tiles=tiles,
                agent_parameters=[dict(height=k[0],radius=k[1],climb=k[2],tiles=v) for k,v in params.items()],
                embedded_links=embedded_links,links=links,
                limitation='navigation surfaces only; no native collision bodies or dynamic obstacles')


def report(files):
    started=time.perf_counter()
    stops=[]
    runs=[]
    for file in files:
        run=str(file.parent.parent)
        receipt=file.parent.parent.parent/'match.json'
        metadata=json.loads(receipt.read_text(encoding='utf-8-sig')) if receipt.is_file() else {}
        with file.open(encoding="utf-8-sig",errors="replace") as stream:
            raw=scan(stream,run)
        stops.extend(summarize_stop(s,raw['end']) for s in raw['stops'])
        runs.append(dict(run=run, file=str(file), bytes=file.stat().st_size, end=raw['end'],
                         source_sha=(metadata.get('ci') or {}).get('sha',metadata.get('checkout')),
                         speed=metadata.get('speed'), mesh=metadata.get('mesh',[]),
                         settings=metadata.get('settings',{}), live_trace_seconds=round(raw['live_seconds'],3),
                         event_counts=raw['counts'],warnings=raw['warnings']))
    sites=[]
    for s in stops:
        site=next((v for v in sites if same_site(v['anchor'],s['pos'])),None)
        if site is None:
            site=dict(id=len(sites)+1,anchor=s['pos'],events=[])
            sites.append(site)
        s['site']=site['id']
        site['events'].append(s)
    by_actor=defaultdict(list)
    for s in stops:
        by_actor[(s['run'],s['actor'])].append(s)
    for rows in by_actor.values():
        for i,s in enumerate(rows):
            later=[]
            for other in rows[i+1:]:
                if other['t']-s['t']>60:
                    break
                if other['site']==s['site']:
                    later.append(other)
            s['recurs60']=bool(later)
            s['recurs60_same_life']=any(o['life']==s['life'] for o in later)
            s['recurrence_lines']=[o['line'] for o in later]
    attributed=attribute_seconds(stops,lambda s:s['measured_interval'])
    attributed_place=attribute_seconds(stops,lambda s:(s['residence']['start'],s['residence']['end']))
    for site in sites:
        site.update(aggregate(site['events']))
        site['attributed_stall_seconds']=round(attributed[site['id']],3)
        site['attributed_place_residence_seconds']=round(attributed_place[site['id']],3)
        site['evidence']=site['events'][0]['evidence']
        class_evidence={}
        for s in site['events']:
            cause=s['classification']['cause']
            if cause not in class_evidence:
                rows=([s['previous_exit'],s['evidence'][-1]] if cause=='other_recovery_rearm' else s['evidence'])
                class_evidence[cause]=dict(run=s['run'],actor=s['actor'],rows=rows)
        site['class_evidence']=class_evidence
        site['event_refs']=[dict(run=s['run'],line=s['line']) for s in site.pop('events')]
    mesh=inspect_mesh(Path(__file__).resolve().parents[1]/'RecastBake/meshes')
    for run in runs:
        run['mesh_matches_checkout']=bool(run['mesh']) and all(
            mesh.get('sha256',{}).get(v['file'],'').casefold()==v['sha256'].casefold() for v in run['mesh'])
    if mesh.get('links'):
        for site in sites:
            site['nearest_prescribed_link_endpoint_xy']=round(min(
                xy(site['anchor'],link[key]) for link in mesh['links'] for key in ('start','end')),3)
    total=aggregate(stops)
    speeds={}
    for speed in sorted({str(r['speed']) for r in runs}):
        names={r['run'] for r in runs if str(r['speed'])==speed}
        speeds[speed]=aggregate([s for s in stops if s['run'] in names])
        speeds[speed]['live_trace_seconds']=round(sum(r['live_trace_seconds'] for r in runs if r['run'] in names),3)
    return dict(schema=1, definitions=dict(
        alarm="one UNSTICK step=sprint, not necessarily zero velocity",
        sites="sorted input; first anchor, XY<12 m and abs(dz)<5 m; order dependent, not a physical obstacle ID",
        recurrence="later alarm, same run/EntityId/site within 60 game seconds; same-life subset separately",
        first_step_exit="explicit UNSTICK exit before another step, failed, abort, restart or life boundary",
        measured_stall_seconds="union per run/actor/life of [alarm-stuckFor, terminal]; censored chain ends at last UNSTICK row; not total physical immobility",
        measured_recovery_seconds="same union starting at alarm; overlapping alarm windows never added twice",
        place_residence_seconds="union [alarm-stuckFor, first trace outside alarm XY<12/abs(dz)<5 or death]; gaps>1s and EOF censored; includes moving and possible intentional holds, NOT exact lost life",
        attribution="site attributed seconds sum to total (before rounding); overlapping sites assigned to earliest interval; inclusive per-site unions also available",
        complete_60="same life observed to 60 s; death is censoring, not success",
        classes="other_recovery_rearm confirms only a renewed alarm <=0.3s after physical exit with old stuckFor; initial physical cause remains unknown; all other signatures/candidates are noncausal"),
        runs=runs,mesh_audit=mesh,total=total,by_speed=speeds,sites=sorted(sites,key=lambda s:-s['stops']),events=stops,
        elapsed_seconds=round(time.perf_counter()-started,3))


def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('matches',nargs='+')
    parser.add_argument('--json',action='store_true',help='write complete JSON to stdout')
    args=parser.parse_args(argv)
    try:
        result=report(discover(args.matches))
    except (OSError,ValueError,KeyError) as e:
        parser.exit(2,f'error: {e}\n')
    if args.json:
        if hasattr(sys.stdout,'reconfigure'):
            sys.stdout.reconfigure(encoding='utf-8')
        json.dump(result,sys.stdout,ensure_ascii=False,separators=(',',':'))
        print()
    else:
        print(json.dumps(result['total'],ensure_ascii=False))
        print('anchor                     stops runs bots stall_game_s first_exit recur60 classes')
        for site in result['sites']:
            print(f"{str(tuple(round(v,1) for v in site['anchor'])):26} {site['stops']:5} {site['runs']:4} {site['bots']:4} "
                  f"{site['measured_stall_seconds']:12.3f} {site['first_step_exits']:10} {site['recurrence_within60']:7} {site['classes']}")
        print(f"Parsed {len(result['runs'])} runs in {result['elapsed_seconds']:.3f}s. See --json for line evidence, pre10 and definitions.")
    return 0


if __name__=='__main__':
    raise SystemExit(main())
