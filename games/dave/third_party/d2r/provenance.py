"""离线重写的来源凭据；只记录哈希、规则和工具版本，不记录游戏内容。"""
import hashlib
from importlib.metadata import version
import json
from pathlib import Path
import platform
import re

TOOLS = ('patch_nso.py', 'call_window.py', 'relr.py', 'provenance.py')
OUTPUTS = ('patched.bin', 'fixups.tsv', 'gates.tsv', 'sites.tsv', 'cuts.tsv', 'params.tsv', 'obs.tsv')
OPTIONS = {'ruleset': 'native', 'private_gates': False}
SHARED_TOOLS = {'shared/third_party/d2r/relr.py':
                Path(__file__).resolve().parents[4] / 'shared/third_party/d2r/relr.py'}


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(4 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def tool_identity(folder):
    result = {name: sha256(Path(folder) / name) for name in TOOLS}
    result.update({name: sha256(path) for name, path in SHARED_TOOLS.items()})
    return result


def dependencies():
    return {name: version(name) for name in ('lz4', 'capstone')}


def snapshot(source, folder, module, options):
    if not re.fullmatch(r'[A-Za-z0-9_]+', module):
        raise ValueError('无效的模块名')
    return {'schema': 1, 'module': module, 'input_sha256': sha256(source),
            'tools': tool_identity(folder), 'dependencies': dependencies(),
            'python': platform.python_version(), 'options': dict(options)}


def record(source, folder, output, identity):
    if sha256(source) != identity['input_sha256'] or tool_identity(folder) != identity['tools']:
        raise ValueError('重写期间输入或工具发生变化，拒绝记录成功结果')
    out = Path(output)
    module = identity['module']
    result = dict(identity)
    result['outputs'] = {ext: sha256(out / f'{module}.{ext}') for ext in OUTPUTS}
    target = out / f'{module}.provenance.json'
    temp = out / f'{module}.provenance.partial'
    temp.write_text(json.dumps(result, indent=2) + '\n')
    temp.replace(target)
    return result


def verify(output, folder, module, input_sha256):
    out = Path(output)
    data = json.loads((out / f'{module}.provenance.json').read_text())
    if data.get('schema') != 1 or data.get('module') != module or data.get('input_sha256') != input_sha256:
        raise ValueError(f'{module}: 重写输入凭据不匹配，请从原始 NSO 重新生成')
    if data.get('options') != OPTIONS:
        raise ValueError(f'{module}: 不是 native / private_gates=0 的重写结果')
    if data.get('tools') != tool_identity(folder) or data.get('dependencies') != dependencies():
        raise ValueError(f'{module}: 重写工具或依赖已改变，请重新生成')
    if set(data.get('outputs', {})) != set(OUTPUTS):
        raise ValueError(f'{module}: 重写产物清单不完整')
    for ext in OUTPUTS:
        if sha256(out / f'{module}.{ext}') != data['outputs'][ext]:
            raise ValueError(f'{module}: 重写产物已改变：{ext}')
    return data
