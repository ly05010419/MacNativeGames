from pathlib import Path
import os,subprocess,time,shutil,json
import argparse
parser=argparse.ArgumentParser(description="Measure an isolated copy of a save; does not launch or terminate the installed App.")
parser.add_argument('--work',type=Path,required=True)
parser.add_argument('--profile',type=Path,required=True,help='Profile to copy; never modified in place')
parser.add_argument('--out',type=Path,required=True)
parser.add_argument('--modes',default='0,1,1,0',help='Comma-separated spatial off/on values')
parser.add_argument('--start-index',type=int,default=0)
args=parser.parse_args()
r=args.out.expanduser().resolve();r.mkdir(parents=True,exist_ok=True)
work=args.work.expanduser().resolve()
modes=[int(x) for x in args.modes.split(',')]
if not modes or any(x not in (0,1) for x in modes):parser.error('modes must contain only 0 and 1')
template=r/'profile-template'
if not template.exists():shutil.copytree(args.profile.expanduser().resolve(),template)
all_results=[]
def wait_report(path,p):
 start=time.monotonic()
 while True:
  if path.exists():
   try:return json.loads(path.read_text())
   except json.JSONDecodeError:pass
  if p.poll() is not None:raise RuntimeError(f'runtime exited {p.returncode}')
  if time.monotonic()-start>15:raise RuntimeError(f'report timeout {path}')
  time.sleep(.1)
for index,enabled in enumerate(modes,start=args.start_index):
 d=r/f'run-{index}-{enabled}';d.mkdir();shutil.copytree(template,d/'profile')
 inp=d/'input.txt';inp.write_text('')
 env=dict(os.environ)
 for key in ['TOTK_SPATIAL_TRACE','TOTK_SPATIAL_PCM','TOTK_SPATIAL_LIVE','TOTK_SPATIAL_OVERRIDE','TOTK_SPATIAL_OUTPUT_TEST','TOTK_AUDIO_OFF','TOTK_AUDIO_CAPTURE']:env.pop(key,None)
 env.update(TOTK_SPATIAL_OUTPUT=str(enabled),TOTK_PROFILE_DIR=str(d/'profile'),TOTK_GAME_SLOT_DIR=str(d/'slot'),TOTK_SHADER_CACHE=str(r/'shader-cache'),TOTK_ROMFS_PROOF_DIR=str(r/'proof'),TOTK_IGNORE_USER_INPUT='1',TOTK_INPUT_FILE=str(inp),TOTK_AUTOLOAD='1',TOTK_GPU_ALLOW_SUBMIT='1',TOTK_GPU_WIDEN='1',TOTK_GPU_BLOCKRT='1',TOTK_GPU_MIDCLEAR='1',TOTK_WARM_BEFORE_TITLE='0',TOTK_WARM_SHARED='0',TOTK_WARM_LIGHT='0',TOTK_SHADER_SEED_DIR=str(work/'build/shader-seed/v143'),TOTK_SHADER_SEED_IN_PLACE='1',TOTK_SHADER_XLATE=str(work/'prebuilt/macos-arm64/totk_xlate'),TOTK_UNCAPPED_HZ='60',TOTK_OUTPUT_RES='1920x1080',TOTK_MFX='0')
 with (d/'runtime.log').open('w') as log:
  p=subprocess.Popen([str(work/'build/totk-native-perf-v143'),'rewritten/v143','boot'],cwd=work,env=env,stdout=log,stderr=subprocess.STDOUT)
  (d/'pid').write_text(str(p.pid));print('run',index,'spatial',enabled,'pid',p.pid,flush=True)
  try:
   started=time.monotonic()
   while 'load started (' not in (d/'runtime.log').read_text(errors='replace'):
    if p.poll() is not None:raise RuntimeError(f'exited before save {p.returncode}')
    if time.monotonic()-started>180:raise RuntimeError('load timeout')
    time.sleep(1)
   print('loaded; warm for 25 s',flush=True);time.sleep(25)
   def report(label):
    path=d/f'{label}.json'
    with inp.open('a') as f:f.write('spatialperf '+str(path)+'\n')
    return wait_report(path,p)
   start=report('idle-start');print('idle measurement',flush=True);time.sleep(20);end=report('idle-end')
   all_results.append(dict(run=index,enabled=enabled,phase='idle',start=start,end=end))
   start=report('motion-start');print('motion measurement',flush=True)
   for command in ['key 124 750','key 123 750','key 126 550','key 125 550','key 13 1200']:
    with inp.open('a') as f:f.write(command+'\n')
    time.sleep(4)
   end=report('motion-end');all_results.append(dict(run=index,enabled=enabled,phase='motion',start=start,end=end))
   (r/'raw-results.json').write_text(json.dumps(all_results))
   print('run complete',index,flush=True)
  finally:
   if p.poll() is None:
    p.terminate()
    try:p.wait(timeout=15)
    except subprocess.TimeoutExpired:p.kill();p.wait()
print('ALL COMPLETE',flush=True)
