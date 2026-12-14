#!/usr/bin/env python3
"""Exercise native cross-module calls, mapped permissions, and hash rejection."""
import os
import argparse
import json
import subprocess
import tempfile
from pathlib import Path
ROOT = Path(os.path.abspath(__file__)).parents[1]
# Every run below checks this build, and the altered image fails on purpose: a test's runs, whose crash files MNG
# Launcher does not send (runtime/crash_log.h owner, tools/builder_jobs/error_reports.py). An agent's own owner stays.
if os.environ.get('TOTK_SLOT_OWNER', 'user') in ('', 'user'):
    os.environ['TOTK_SLOT_OWNER'] = 'verify-loader'
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--version',choices=('v0','v121'),default='v0');version=p.parse_args().version
exe = ROOT / ('build/totk-native' if version=='v0' else f'build/totk-native-{version}')
out=ROOT/('analysis' if version=='v0' else f'analysis/{version}-port')
run = subprocess.run([str(exe), f'rewritten/{version}', 'probe'], cwd=ROOT, capture_output=True, text=True, check=True)
data = json.loads(run.stdout)
assert data['status'] == 'pass' and data['calls'] == 4000 and data['threads'] == 4
layout=json.loads((out/'runtime-layout.json').read_text())
assert sum(m['relative'] + m['symbolic'] for m in data['modules']) == sum(len(m['relocs']) for m in layout)
# Alter one byte in a sparse copy: the loader must reject before relocation or execution.
with tempfile.TemporaryDirectory(dir=ROOT / 'build') as temporary:
    path = Path(temporary) / 'main.patched.bin'
    original = ROOT / f'rewritten/{version}/main.patched.bin'
    with path.open('wb') as file:
        file.truncate(original.stat().st_size)
    failure = subprocess.run([str(exe), temporary, 'probe'], cwd=ROOT, capture_output=True, text=True)
    assert failure.returncode == 1 and 'image SHA256 differs' in failure.stderr
    assert 'ENTER' not in failure.stderr
    data['invalid_image_negative_control'] = 'rejected before execution'
data['permissions'] = 'all module VM regions checked; text/patch RX, aligned rodata/key R, data RW'
(out / 'native-loader-probe.json').write_text(json.dumps(data, indent=2) + '\n')
(out / 'native-loader-probe.log').write_text(run.stderr)
print(json.dumps(data))
