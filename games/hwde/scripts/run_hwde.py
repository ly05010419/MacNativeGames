#!/usr/bin/env python3
"""Run a bounded Hyrule Warriors: Definitive Edition diagnostic with a new disposable profile.

Each run gets its own profile, save, temp, shader cache and log under <work>/validation/<session>, so
nothing of this game touches another port's folders; the host's own paths all follow DM_ROOT and the
DM_* variables set below. The run is bounded by --seconds and its shutdown is verified: terminate,
wait five seconds, then kill, and run.json records the exit code and the elapsed time either way --
plus `timed_out` and `stopped_by`, because a run we stopped ourselves exits at -SIGTERM and that is not
the host dying. scripts/boot_report.py reads those two rather than inferring the deadline from the clock.

It refuses to start while the ABI gate is closed (scripts/abi_gate.py). That is deliberate: this game
is SDK 3.5.1 / NVN API 53 and the donor host's nvn.h was shaped for SDK 16, so booting before the NVN
object sizes are confirmed risks the host writing past the end of the game's own objects.
"""
import argparse
import fcntl
import hashlib
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import time

from build_hwde import GAME, TITLE, first_boot_hold


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work-dir',type=Path,required=True)
    parser.add_argument('--session',required=True,help='new session name under WORK/validation')
    parser.add_argument('--seconds',type=float,default=60)
    parser.add_argument('--shader-cache',type=Path,help='explicit diagnostic cache; default full offline build')
    parser.add_argument('--host-from',type=Path,help='explicit prior host snapshot for a recorded regression run')
    parser.add_argument('--fps',type=int,choices=(0,30,60),help='presentation target; 0 keeps the game\'s own timing, which it sets to 60 for menus and battles and 30 for movies')
    parser.add_argument('--fixed-step',action='store_true',help='diagnostic: use 1/target instead of measured dynamic step')
    parser.add_argument('--window',action='store_true')
    parser.add_argument('--audio',action='store_true')
    parser.add_argument('--save-from',type=Path,help='copy an existing validation save into this disposable session')
    parser.add_argument('--keys',help='scripted controller actions (DM_KEYS), not a game keys file')
    parser.add_argument('--package',help='version to run when the work folder holds several, e.g. v65536')
    args=parser.parse_args()
    w=args.work_dir.expanduser().resolve();b=w/'build'
    gate=subprocess.run([sys.executable,str(GAME/'scripts/abi_gate.py')],capture_output=True,text=True)
    print(gate.stdout,end='',flush=True)
    if gate.returncode:
        raise ValueError("the ABI gate is closed: this game's NVN object sizes are not confirmed, so the "
                         'host must not run over its objects. See scripts/abi_gate.py.')
    held=first_boot_hold()
    if held: raise ValueError('the first boot is held: '+held+' (assets/first-boot.json)')
    if w==GAME.parents[1] or GAME.parents[1] in w.parents:
        parser.error('work must be outside the checkout')
    if Path(args.session).name != args.session or args.session in ('.','..') or args.seconds<=0:
        parser.error('use a simple new session name and a positive duration')
    cache=(args.shader_cache or b/'shader/cache').expanduser().resolve()
    host=(args.host_from or b/'tools/dmhost').expanduser().resolve()
    r=w/'validation'/args.session;r.mkdir(parents=True,exist_ok=False)
    for d in ('save','temp'):(r/d).mkdir()
    if args.save_from:
        shutil.copytree(args.save_from.expanduser().resolve(),r/'save',dirs_exist_ok=True)
    subprocess.run(['cp','-cR',str(w/f'source/dm/games/{TITLE}'),str(r/'profile')],check=True)
    ctl=r/'control.txt';ctl.touch()
    tags=sorted(p.name for p in (b/'extract').iterdir() if (p/'RomFS').is_dir())
    tag=args.package or (tags[0] if len(tags)==1 else None)
    if tag not in tags:raise ValueError(f'choose --package, one of: {" ".join(tags)}')
    e=dict(os.environ,DM_ROOT=str(b),DM_ROMFS=str(b/'extract'/tag/'RomFS'),
           DM_SAVE=str(r/'save'),DM_TEMP=str(r/'temp'),DM_MSL_DIR=str(cache),
           DM_FONT_DIR=str(b/'font'),DM_NVN_SHMAP=str(r/'profile/shader_map.tsv'),
           DM_LANG='en-US',DM_METAL_RUNTIME='0',DM_BOOTPROF='1',DM_CTL=str(ctl),
           DM_PSO_RECORD=str(r/'pso-record.tsv'),DM_NVN_TSV=str(r/'frames.tsv'),DM_NVN_TSV_CALLS='0',
           DM_WINDOW=str(int(args.window)),DM_AUDIO=str(int(args.audio)))
    if not args.window:e.pop('DM_WINDOW',None)
    if args.keys:e['DM_KEYS']=args.keys
    if args.fps is not None:e['DM_FPS_TARGET']=str(args.fps)
    if args.fixed_step:e['DM_DYNAMIC_FPS']='0'
    # One diagnostic at a time across disposable profiles. Existing user games
    # are detected, never killed to make room for a test.
    with (w/'diagnostic.lock').open('a') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        processes=subprocess.check_output(['pgrep','-x','dmhost'],text=True) if subprocess.run(['pgrep','-x','dmhost'],capture_output=True).returncode==0 else ''
        if processes.strip():raise ValueError('a dmhost is already running; finish it before this diagnostic')
        # Freeze the executable and rewrite outputs for this run. A later build
        # cannot replace the executable currently mapped by the diagnostic.
        shutil.copy2(host,r/'dmhost')
        subprocess.run(['cp','-cR',str(b/f'patched_{tag}'),str(r/'patched')],check=True)
        command=[str(r/'dmhost'),str(r/'patched')]
        record=dict(command=command,environment={k:v for k,v in e.items() if k.startswith('DM_')},
                    host_sha256=hashlib.sha256((r/'dmhost').read_bytes()).hexdigest(),
                    source_revision=subprocess.check_output(['git','rev-parse','HEAD'],cwd=GAME,text=True).strip(),
                    duration_limit=args.seconds)
        from inspect_inputs import sha256
        record['rewritten_outputs']={p.name:sha256(p) for p in sorted((r/'patched').iterdir()) if p.is_file()}
        record['profile_files']={p.relative_to(r/'profile').as_posix():sha256(p) for p in sorted((r/'profile').rglob('*')) if p.is_file()}
        record['initial_save']={p.relative_to(r/'save').as_posix():sha256(p) for p in sorted((r/'save').rglob('*')) if p.is_file()}
        (r/'run.json').write_text(json.dumps(record,indent=2)+'\n')
        start=time.monotonic()
        with (r/'host.log').open('w') as log:
            p=subprocess.Popen(command,cwd=r,env=e,stdout=log,stderr=subprocess.STDOUT)
            (r/'pid').write_text(str(p.pid))
            stopped=None
            try:p.wait(timeout=args.seconds)
            except subprocess.TimeoutExpired:
                # The deadline is ours, so the signal that enforces it is ours too. It goes into run.json
                # as a fact: a bounded run ends at -SIGTERM, and without this the report read its own
                # shutdown as the host being killed from outside (2026-11-29). Nothing downstream guesses
                # it back from the elapsed time -- that reads a crash at the 60th second as a clean stop.
                stopped='terminate'
                p.terminate()
                try:p.wait(timeout=5)
                except subprocess.TimeoutExpired:stopped='kill';p.kill();p.wait()
        record.update(exit=p.returncode,elapsed=time.monotonic()-start,
                      timed_out=stopped is not None,stopped_by=stopped)
        (r/'run.json').write_text(json.dumps(record,indent=2)+'\n')
        print(f'Exit {p.returncode}; diagnostic records: {r}')
        # The first boot is one event, watched once: it ends with the report rather than with the path to
        # a log nobody opens (scripts/boot_report.py --read, ours; it reads and starts nothing)
        subprocess.run([sys.executable,str(GAME/'scripts/boot_report.py'),'--read',str(r)])
        return 0 if p.returncode==0 else 1


if __name__=='__main__':
    try:sys.exit(main())
    except (OSError,ValueError,subprocess.CalledProcessError) as error:sys.exit(f'error: {error}')
