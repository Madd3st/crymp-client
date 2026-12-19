"""Replay archived dry Shore searches. Traffic is estimated from MOVE TRACE."""
import collections
from pathlib import Path
import re
import subprocess
import sys
import tempfile

MOVE = re.compile(r'^([\d.]+) .*MOVE TRACE actor=(\d+) kind=bot .*?pos=\((.*?)\).*? speed=([\d.]+).*? health=([\d.]+)')
FAIL = re.compile(r'^([\d.]+) .*?#(\d+) NAV fallback start=\((.*?)\) goal=\((.*?)\)')
QUERY = re.compile(r'^([\d.]+) .*?#(\d+) PATHQUERY .*?start=\((.*?)\) goal=\((.*?)\)')


def samples(trace, dest, has_queries):
    last = {}
    count = 0
    with trace.open(encoding='utf8', errors='replace') as lines:
        for line in lines:
            if 'PATHTIME level-end' in line:
                break
            match = MOVE.match(line)
            if match:
                t, actor, pos, speed, hp = match.groups()
                if float(t) >= last.get(actor, 0) + 1 and float(speed) > 1 and float(hp) > 0:
                    last[actor] = float(t)
                    print(t, 0, pos.replace(',', ' '), 0, 0, 0, file=dest)
            if 'result=search_exhausted' in line and ' water=0 ' in line:
                match = QUERY.match(line)
            elif 'detour_reason=search_exhausted' in line and not has_queries:
                match = FAIL.match(line)
            else:
                continue
            if match:
                t, bot, start, goal = match.groups()
                print(t, bot, start.replace(',', ' '), goal.replace(',', ' '), file=dest)
                count += 1
    return count


if __name__ == '__main__':
    trace, data, exe = map(Path, sys.argv[1:])
    with trace.open(encoding='utf8', errors='replace') as lines:
        count_queries = any(' PATHQUERY ' in line for line in lines)
    with tempfile.TemporaryDirectory() as tmp:
        events = Path(tmp) / 'events.txt'
        with events.open('w') as stream:
            expected = samples(trace, stream, count_queries)
        if not expected:
            sys.exit('No exhausted search samples')
        run = subprocess.run([exe, data/'Shore.navmesh', data/'Shore.links.txt', events],
                             check=True, capture_output=True, text=True)
    results = [line.split() for line in run.stdout.splitlines()]
    for mode, name in enumerate(('base', 'climb+noise', 'climb+noise+estimated traffic')):
        rows = [r for r in results if int(r[2]) == mode]
        if len(rows) != expected:
            sys.exit('Incomplete replay')
        print(name, dict(collections.Counter(r[3] for r in rows)), 'max nodes', max(int(r[4]) for r in rows))
