"""Extract recorded PATHQUERYs without changing archives. Retain source lines and stop associations."""
import argparse
import json
import re
from pathlib import Path

QUERY = re.compile(r'#(\d+) PATHQUERY actor=(\d+).*?start=\((.*?)\) goal=\((.*?)\).*?result=(\S+).*?water=(\d+) layered=(\d+)')
POS = re.compile(r'pos=\((.*?)\)')
CORNER = re.compile(r'corner=\((.*?)\)')

def extract(traces, destination):
    destination.mkdir(parents=True, exist_ok=True)
    rows, stops, sources = [], [], []
    with (destination/'samples.txt').open('w', encoding='utf8') as output:
        for trace in traces:
            last, lift = {}, {}
            sources.append(str(trace))
            with trace.open(encoding='utf8', errors='replace') as lines:
                for number, line in enumerate(lines, 1):
                    if 'MOVE TRACE' in line and 'kind=bot' in line and ' waterZ=' in line:
                        actor = re.search(r'actor=(\d+)', line)
                        pos = POS.search(line)
                        water = re.search(r' waterZ=([-\d.]+)', line)
                        if actor and pos and water:
                            lift[actor[1]] = float(water[1])-float(pos[1].split(',')[2])
                    if ' PATHQUERY ' in line:
                        match = QUERY.search(line)
                        if not match:
                            raise ValueError(f'Unparsed PATHQUERY: {trace}:{number}')
                        bot, actor, start, goal, result, water, layered = match.groups()
                        ident = len(rows)
                        rows.append(dict(source=len(sources)-1, line=number, result=result, water=int(water),
                                         unsupported=bool(re.search(r' (?:avoid|blocks|points)=[1-9]', line))))
                        last[actor] = ident
                        print(ident, bot, layered, water, lift.get(actor, 0), start.replace(',', ' '), goal.replace(',', ' '), file=output)
                    elif 'UNSTICK step=sprint' in line:
                        actor = re.search(r'actor=(\d+)', line)
                        if actor and actor[1] in last:
                            stops.append(dict(query=last[actor[1]], source=len(sources)-1, line=number,
                                              corner=list(map(float, CORNER.search(line)[1].split(',')))))
    (destination/'samples.json').write_text(json.dumps(dict(sources=sources, queries=rows, stops=stops), indent=2), encoding='utf8')
    print(f'Extracted {len(rows)} queries, {len(stops)} stops, {len(sources)} logs')

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('traces', type=Path, nargs='+')
    args = parser.parse_args()
    extract(args.traces, args.out)
