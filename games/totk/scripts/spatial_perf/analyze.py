from pathlib import Path
import json,statistics,math
import argparse
parser=argparse.ArgumentParser(description="Summarize the spatial_perf runner's local JSON counters.")
parser.add_argument('results',type=Path)
parser.add_argument('--out',type=Path,required=True)
args=parser.parse_args()
raw=json.loads(args.results.read_text())
rows=[]
def pct(xs,p):
 xs=sorted(xs)
 return xs[max(0,min(len(xs)-1,math.ceil(p*len(xs))-1))] if xs else 0
for trial in raw:
 a,b=trial['start'],trial['end'];duration=(b['tick']-a['tick'])*b['timebase_numer']/b['timebase_denom']/1e9
 cpu=(b['user_us']+b['system_us']-a['user_us']-a['system_us'])/1e6
 overhead=(a['empty_cpu_ns']+b['empty_cpu_ns'])/2
 sites=[];handler_ns=0
 for before,after in zip(a['sites'],b['sites']):
  calls=after['calls']-before['calls'];samples=[s for s in after['samples'] if a['tick']<s[0]<=b['tick']]
  c=[max(0,s[2]-overhead) for s in samples];w=[s[1] for s in samples]
  mean=statistics.mean(c) if c else 0;handler_ns+=calls*mean
  sites.append(dict(site=after['site'],calls=calls,calls_per_second=calls/duration,timed_samples=len(samples),handler_cpu_mean_us=mean/1000,handler_cpu_p95_us=pct(c,.95)/1000,handler_wall_mean_us=(statistics.mean(w) if w else 0)/1000,handler_wall_p95_us=pct(w,.95)/1000))
 rows.append(dict(run=trial['run'],enabled=trial['enabled'],phase=trial['phase'],seconds=duration,cpu_seconds=cpu,cpu_percent_one_core=cpu/duration*100,frames=b['frames']-a['frames'],average_fps=(b['frames']-a['frames'])/duration,calls_per_second=sum(s['calls_per_second'] for s in sites),estimated_handler_cpu_ms_per_second=handler_ns/1e6/duration,empty_clock_pair_cpu_ns=overhead,sites=sites))
report=dict(rows=rows)
args.out.write_text(json.dumps(report,indent=2)+'\n')
for row in rows:print('run',row['run'],'on',row['enabled'],row['phase'],f"CPU {row['cpu_percent_one_core']:.2f}% FPS {row['average_fps']:.2f} calls/s {row['calls_per_second']:.1f} handler {row['estimated_handler_cpu_ms_per_second']:.3f} ms/s",[(s['site'],round(s['handler_cpu_mean_us'],3),s['timed_samples']) for s in row['sites'] if s['calls']])
