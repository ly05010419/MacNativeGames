#!/usr/bin/env python3
"""把已经准备并编译好的 Dave 本体打包成独立 macOS App。

只复制白名单运行文件，不下载、不解密、不导入存档，也不覆盖已有 App。
新 App 含用户游戏内容和系统字体，仅供本机持有人个人使用，不得提交或分发。
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import plistlib
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BINARIES = ('build/dave-native', 'build/shader-service/totk_xlate',
            'build/spirv-cross/spirv-cross')
MODULES = ('main', 'subsdk0', 'sdk')
SEED_NAME = re.compile(r'^(?:[0-9a-f]{64}\.variants|[0-9a-f]{64}-[0-9a-f]{12}_b\.(?:metal|json|metallib))$')


class PackageError(Exception):
    pass


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(4 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def regular_file(root, relative):
    path = root / relative
    # 工作目录（build、extracted 等）可以是指向 Debug 目录的符号链接；文件本身不能是链接，且必须落在该目录内。
    parts = Path(relative).parts
    base = (root / parts[0] if len(parts) > 1 else root).resolve() if parts and '..' not in parts and not Path(relative).is_absolute() else None
    if base is None or path.is_symlink() or not path.is_file() or base not in path.resolve().parents:
        raise PackageError(f'运行文件缺失或不是目录内的普通文件：{relative}')
    return path


def clone_file(source, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    if destination.exists() or destination.is_symlink():
        raise PackageError(f'拒绝覆盖目标文件：{destination}')
    # APFS clone 不重复占用游戏数据块；其他文件系统回退为普通复制。
    if subprocess.run(['/bin/cp', '-c', str(source), str(destination)],
                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
        if destination.exists():
            destination.unlink()  # 仅删除这次失败复制产生的新文件。
        shutil.copy2(source, destination)


def system_binary(path):
    subprocess.run(['lipo', '-verify_arch', 'arm64', str(path)], check=True, capture_output=True)
    lines = subprocess.check_output(['otool', '-L', str(path)], text=True).splitlines()[1:]
    for line in lines:
        library = line.strip().split(' (compatibility', 1)[0]
        if library and not library.startswith(('/System/Library/', '/usr/lib/')):
            raise PackageError(f'{path.name} 仍依赖非系统库：{library}')
    report = subprocess.check_output(['xcrun', 'vtool', '-show-build', str(path)], text=True)
    versions = re.findall(r'^\s*minos\s+(\d+(?:\.\d+)+)', report, re.M)
    if not versions:
        raise PackageError(f'无法确定 {path.name} 的最低系统版本')
    return max(versions, key=version_tuple)


def version_tuple(value):
    return tuple(int(part) for part in value.split('.'))


def verified_parts(root):
    expected = json.loads((root / 'assets/expected-base.json').read_text())
    for name, sha in expected['exefs'].items():
        if digest(regular_file(root, f'extracted/base/exefs/{name}')) != sha:
            raise PackageError(f'本体 ExeFS 哈希不符：{name}')
    # 绑定当前装载器生成表所记录的重写产物，不从文件名推断版本。
    rows = {}
    pattern = re.compile(r'\.name="([^"]+)",\.digest="([0-9a-f]{64})"')
    with (root / 'build/runtime_tables.h').open() as stream:
        for line in stream:
            match = pattern.search(line)
            if match:
                rows[match[1]] = match[2]
    if set(rows) != set(MODULES):
        raise PackageError('模块表不是预期的三个 Dave 模块')
    parts = list(BINARIES)
    for name in MODULES:
        rel = f'rewritten/base/{name}.patched.bin'
        if digest(regular_file(root, rel)) != rows[name]:
            raise PackageError(f'重写映像不匹配装载器模块表：{name}')
        parts.append(rel)
    romfs = 'extracted/base/romfs/romfs.bin'
    if digest(regular_file(root, romfs)) != expected['romfs_sha256']:
        raise PackageError('本体 RomFS 哈希不符')
    index = 'extracted/base/romfs/runtime-index.bin'
    config = (root / 'build/romfs_config.h').read_text()
    for key, relative in (('ROMFS_IMAGE_SHA256', romfs), ('ROMFS_INDEX_SHA256', index)):
        match = re.search(r'#define ' + key + r' "([0-9a-f]{64})"', config)
        if not match or digest(regular_file(root, relative)) != match[1]:
            raise PackageError(f'资源与当前生成头文件不匹配：{relative}')
    parts.extend((romfs, index))
    fonts = json.loads((root / 'extracted/firmware/shared-fonts/manifest.json').read_text())
    if fonts['status'] != 'pass' or [f['type'] for f in fonts['fonts']] != list(range(6)):
        raise PackageError('系统字体清单无效')
    for item in fonts['fonts']:
        name = f"{item['type']}-{item['name']}.bfttf"
        if '/' in name or '\\' in name:
            raise PackageError('字体路径无效')
        relative = 'extracted/firmware/shared-fonts/' + name
        if digest(regular_file(root, relative)) != item['sha256']:
            raise PackageError(f'字体哈希不符：{name}')
        parts.append(relative)
    return expected, parts


def make_seed(root, game):
    cache = root / 'build/shader-cache'
    files = sorted(p for p in cache.iterdir() if SEED_NAME.fullmatch(p.name)) if cache.is_dir() else []
    shaders = sum(p.name.endswith('_b.metal') for p in files)
    if not shaders:
        return 0
    target = game / 'build/shader-seed'
    target.mkdir()
    hashes = {}
    for path in files:
        path = regular_file(root, str(path.relative_to(root)))
        clone_file(path, target / path.name)
        hashes[path.name] = digest(target / path.name)
    collected = cache / 'pso_collected.tsv'
    rows = list(dict.fromkeys(collected.read_text().splitlines())) if collected.is_file() else []
    (target / 'pso_manifest.tsv').write_text('\n'.join(rows) + '\n')
    hashes['pso_manifest.tsv'] = digest(target / 'pso_manifest.tsv')
    chain = re.search(r'#define DMSH_CHAIN "([^"]+)"',
                      (root / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text())
    if not chain:
        raise PackageError('着色器链标识缺失')
    (target / 'seed-manifest.json').write_text(json.dumps({
        'chain': chain[1], 'schema': 1, 'shaders': shaders, 'files': hashes}, indent=2) + '\n')
    return shaders


def launcher():
    return '''#!/bin/zsh
set -eu
umask 077
GAME="${0:A:h}/../Resources/game"
GAME="${GAME:A}"
# 打包器问一次（first_check）：游戏程序在就运行 App 里的一个小程序，不启动游戏，也不写任何文件
if [[ "${1:-}" == --check ]]; then
  [[ -x "$GAME/build/dave-native" ]] && exec "$GAME/build/spirv-cross/spirv-cross" --help >/dev/null 2>&1
  exit 1
fi
DATA="${DAVE_DATA_DIR:-$HOME/Library/Application Support/MacNativeGames/Dave}"
LOGS="${DAVE_LOG_DIR:-$HOME/Library/Logs/MacNativeGames/Dave}"
MODE="${DAVE_NATIVE_MODE:-boot}"
case "$MODE" in boot|probe|probe-fs) ;; *) print -u2 "无效的 Dave 启动模式"; exit 2 ;; esac
mkdir -p "$DATA/profile" "$DATA/shader-cache" "$DATA/game-slot" "$DATA/romfs-proof" "$LOGS"
LOG="$LOGS/dave-$(date +%Y%m%d-%H%M%S)-$$.log"
# App 不继承开发测试的自动按键、自动读档、探针或外部游戏补丁。
unset TOTK_INPUT_FILE TOTK_INPUT_SCRIPT TOTK_AUTOLOAD TOTK_HEADLESS TOTK_VERIFY_STARTUP
unset TOTK_PROBE_GPU TOTK_PROBE_NEGATIVE TOTK_EXPORT_IOS TOTK_PCHTXT TOTK_CONTROLS
unset TOTK_GAME_SLOT_FD TOTK_SLOT_TOKEN TOTK_SLOT_WRAPPER_PID
export TOTK_SLOT_OWNER=user TOTK_SLOT_PURPOSE="Dave 人工测试"
export TOTK_PROFILE_DIR="$DATA/profile" TOTK_SHADER_CACHE="$DATA/shader-cache"
export TOTK_GAME_SLOT_DIR="$DATA/game-slot" TOTK_ROMFS_PROOF_DIR="$DATA/romfs-proof"
export TOTK_SHARED_FONTS="$GAME/extracted/firmware/shared-fonts"
export TOTK_ROMFS="$GAME/extracted/base/romfs" TOTK_ROMFS_PATCHES=0 TOTK_ROMFS_MODS=0
export TOTK_GPU_ALLOW_SUBMIT=1 TOTK_GPU_WIDEN=1 TOTK_GPU_BLOCKRT=1 TOTK_GPU_MIDCLEAR=1
export TOTK_MFX_UPSCALE=0 TOTK_ASSUME_FOCUS=1 TOTK_WINDOW_SIZE=1280x720
cd "$GAME"
exec "$GAME/build/dave-native" "$GAME/rewritten/base" "$MODE" >"$LOG" 2>&1
'''


def first_check(app):
    """新的 .app 文件夹里第一个程序启动时，macOS 会把整个 App 读一遍，之后就记住了（35 GB 实测 231 秒，2026-12-23）。
    打包时先做完，玩家第一次打开就不用对着没有画面的屏幕等。"""
    print('macOS 正在把新 App 检查一遍（几分钟，只有这一次）', flush=True)
    done = subprocess.run([app / 'Contents/MacOS/Dave', '--check'], capture_output=True, text=True)
    if done.returncode:
        raise PackageError(f'App 打不开：{(done.stdout + done.stderr).strip() or f"退出码 {done.returncode}"}')


def publish(stage, output):
    """放到最终位置，在那里检查一遍（macOS 按文件夹记住）；打不开就收回来，不留在那里挡住下一次打包。"""
    if output.exists() or output.is_symlink():
        raise PackageError('打包期间输出路径已出现，保留原文件')
    stage.rename(output)
    try:
        first_check(output)
    except BaseException:
        output.rename(stage)
        raise


def package(root, output, include_seed=True):
    if output.suffix != '.app' or output.exists() or output.is_symlink():
        raise PackageError('输出必须是尚不存在的 .app 路径；现有版本不自动覆盖')
    # 只检查是否过期，避免打包时改变用户已确认可工作的二进制。
    if subprocess.run(['make', '-q', 'runtime'], cwd=root, capture_output=True).returncode:
        raise PackageError('构建已过期或不完整，请先 make runtime，再确认运行结果')
    expected, parts = verified_parts(root)
    minimum = max((system_binary(regular_file(root, p)) for p in BINARIES), key=version_tuple)
    output.parent.mkdir(parents=True, exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix='.dave-package-', suffix='.app', dir=output.parent))
    try:
        resources = stage / 'Contents/Resources'
        game = resources / 'game'
        game.mkdir(parents=True)
        source_sha = digest(root / BINARIES[0])
        for relative in parts:
            clone_file(regular_file(root, relative), game / relative)
        seed_count = make_seed(root, game) if include_seed else 0
        clone_file(regular_file(root, 'extracted/base/AppIcon.icns'), resources / 'AppIcon.icns')
        macos = stage / 'Contents/MacOS'
        macos.mkdir()
        entry = macos / 'Dave'
        entry.write_text(launcher())
        entry.chmod(0o755)
        info = {'CFBundleExecutable': 'Dave', 'CFBundleIdentifier': 'org.macnativegames.dave',
                'CFBundleName': 'DAVE THE DIVER', 'CFBundleDisplayName': 'DAVE THE DIVER',
                'CFBundlePackageType': 'APPL', 'CFBundleShortVersionString': '1.0.0',
                'CFBundleVersion': '1', 'DAVEGameVersion': expected['version'],
                'CFBundleIconFile': 'AppIcon', 'LSMinimumSystemVersion': minimum,
                'LSArchitecturePriority': ['arm64'], 'NSHighResolutionCapable': True,
                'LSApplicationCategoryType': 'public.app-category.games'}
        with (stage / 'Contents/Info.plist').open('wb') as f:
            plistlib.dump(info, f)
        for relative in BINARIES:
            subprocess.run(['codesign', '--force', '--sign', '-', str(game / relative)], check=True, capture_output=True)
        # 只记录相对路径和哈希，不记录密钥、本机用户名或原始 ROM 路径。
        manifest = {'schema': 1, 'game_version': expected['version'], 'title_id': expected['title_id'],
                    'minimum_macos': minimum, 'source_runtime_sha256': source_sha,
                    'shader_seed_count': seed_count,
                    'files': {str(p.relative_to(resources)): digest(p) for p in sorted(game.rglob('*')) if p.is_file()}}
        (resources / 'build-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
        subprocess.run(['codesign', '--force', '--sign', '-', str(stage)], check=True, capture_output=True)
        subprocess.run(['codesign', '--verify', '--deep', '--strict', str(stage)], check=True, capture_output=True)
        publish(stage, output)
        print(json.dumps({'app': str(output), 'game_version': expected['version'],
                          'minimum_macos': minimum, 'shader_seed_count': seed_count,
                          'signature': 'ad-hoc，已通过严格校验，未公证'}, ensure_ascii=False, indent=2))
    finally:
        if stage.exists():
            shutil.rmtree(stage)  # 仅清理本次创建的临时包。


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=Path.home() / 'Applications/DAVE THE DIVER.app')
    parser.add_argument('--no-shader-seed', action='store_true')
    args = parser.parse_args()
    if platform.system() != 'Darwin' or platform.machine() != 'arm64':
        parser.error('需要 Apple silicon macOS')
    try:
        package(ROOT, args.out.expanduser().absolute(), not args.no_shader_seed)
    except (PackageError, OSError, subprocess.CalledProcessError, ValueError, KeyError) as exc:
        parser.exit(1, f'打包失败：{exc}\n')


if __name__ == '__main__':
    main()
