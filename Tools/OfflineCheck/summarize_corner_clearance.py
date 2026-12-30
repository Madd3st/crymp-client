"""Summarize C++ route replay CSVs, preserving limitations of old traces."""
import csv
import json
import math
import argparse
from collections import Counter
from pathlib import Path

def load_csv(path):
    with path.open('rb') as stream:
        encoding = 'utf16' if stream.read(2) in (b'\xff\xfe', b'\xfe\xff') else 'utf8'
    with path.open(encoding=encoding) as stream:
        return list(csv.DictReader(stream))

def summarize(folder):
    meta = json.loads((folder/'samples.json').read_text(encoding='utf8'))
    queries = load_csv(folder/'queries.csv')
    corners = load_csv(folder/'corners.csv')
    assert len(queries) == len(meta['queries'])
    by_query = {}
    for row in corners:
        by_query.setdefault(int(row['id']), []).append(row)
    eligible = [r for r in corners if r['final']=='0' and r['link']=='0' and not meta['queries'][int(r['id'])]['water']]
    def changes(rows):
        deltas=[(r,float(r['after'])-float(r['legacy'])) for r in rows
                if min(float(r['after']),float(r['legacy']))>=0]
        worse=[r for r,d in deltas if d<-.01]
        return dict(compared=len(deltas), unknown=len(rows)-len(deltas),
                    better_gt_1cm=sum(d>.01 for r,d in deltas),
                    worse_gt_1cm=len(worse),
                    worse_old_legs_valid=sum(r['legacy_bad_legs']=='0' for r in worse),
                    worse_narrow_centre=sum(r.get('narrow')=='1' for r in worse),
                    narrow_centres=sum(r.get('narrow')=='1' for r in rows),
                    crossed_below_10cm=sum(0<=float(r['after'])<.1<=float(r['legacy']) for r in rows),
                    rescued_10cm=sum(0<=float(r['legacy'])<.1<=float(r['after']) for r in rows),
                    remaining_below_10cm=dict(Counter(r.get('residual') or 'unknown'
                        for r in rows if 0<=float(r['after'])<.1)))
    def metric(rows):
        return dict(n=len(rows), **{key:sum(0<=float(r[key])<.4 for r in rows) for key in ('raw','legacy','after')},
                    angle_below_10=sum(float(r['angle'])<10 for r in rows),
                    short_05=sum(int(r['short']) for r in rows), rejected=sum(int(r['projection_rejected']) for r in rows),
                    legacy_bad_legs=sum(int(r['legacy_bad_legs']) for r in rows),
                    new_bad_legs=sum(int(r['new_bad_legs']) for r in rows),
                    changed_bad_legs=sum(int(r['new_bad_legs']) for r in rows if r['moved']=='1'),
                    introduced_bad_legs=sum(max(0,int(r['new_bad_legs'])-int(r['raw_bad_legs'])) for r in rows if r['dry']=='1'),
                    mixed_or_water=sum(r['dry']=='0' for r in rows),
                    boundary_under_01={key:sum(0<=float(r[key])<.1 for r in rows) for key in ('raw','legacy','after')})
    def quantiles(key):
        values=sorted((float(r['query_ms'])+float(r['clearance_ms']) if key=='total_ms' else float(r[key])) for r in queries if r['ok']=='1')
        return {name:values[min(len(values)-1,math.ceil(p*len(values))-1)] for name,p in [('p50',.5),('p95',.95),('p99',.99),('max',1)]}
    matches=[]
    for stop in meta['stops']:
        options = by_query.get(stop['query'], [])
        if not options: continue
        def distance(r): return math.dist([float(r[k]) for k in ('x','y','z')],stop['corner'])
        row=min(options,key=distance)
        if distance(row)<.25: matches.append(row)
    result=dict(queries=len(queries),recorded_ok=sum(q['result']=='ok' for q in meta['queries']),
                replay_ok=sum(q['ok']=='1' for q in queries),
                recorded_ok_now_failed=sum(q['result']=='ok' and r['ok']!='1' for q,r in zip(meta['queries'],queries)),
                unsupported_live_costs=sum(q['unsupported'] for q in meta['queries']),
                corners=metric(eligible),ends=metric([r for r in corners if r['final']=='1']),
                stops_matched=metric(matches),stops_matched_internal=metric([r for r in matches if r['final']=='0']),
                dry_corners=metric([r for r in eligible if r['dry']=='1']),
                query_ms=quantiles('query_ms'),clearance_ms=quantiles('clearance_ms'),total_ms=quantiles('total_ms'))
    dry=[r for r in eligible if r['dry']=='1']
    result['dry_changes']=changes(dry)
    result['dry_incoming_legs']=dict(Counter(r.get('raw_in','unknown') for r in corners if r['dry']=='1'))
    print(json.dumps(result, indent=2))
    (folder/'summary.json').write_text(json.dumps(result,indent=2),encoding='utf8')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('folder',type=Path)
    summarize(parser.parse_args().folder)
