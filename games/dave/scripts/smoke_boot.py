#!/usr/bin/env python3
"""有时限的 Dave 原生启动实验：独立存档、输入通道、画面和日志。

脚本退出或有截图都不代表游戏可玩，必须检查日志并实际查看生成画面。
"""
import argparse
import json
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def stop_group(process):
    try:
        os.killpg(process.pid, signal.SIGTERM)
    except ProcessLookupError:
        pass
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)
        process.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seconds', type=int, default=90)
    parser.add_argument('--press-a-at', type=int, help='在指定秒数发送一次 A；只在查看画面后使用')
    args = parser.parse_args()
    if not 5 <= args.seconds <= 900:
        parser.error('--seconds 必须在 5 到 900 之间')
    if args.press_a_at is not None and not 0 <= args.press_a_at < args.seconds:
        parser.error('--press-a-at 必须在观察期内')
    exe = ROOT / 'build/dave-native'
    if not exe.is_file():
        parser.error('请先执行 make runtime')
    runs = ROOT / 'build/runs'
    runs.mkdir(exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix='boot-', dir=runs))
    (run / 'profile').mkdir()
    commands = run / 'input.txt'
    commands.touch(exist_ok=False)
    cache = ROOT / 'build/shader-cache'
    cache.mkdir(exist_ok=True)
    env = dict(os.environ, TOTK_SLOT_OWNER='dave-port-test', TOTK_CLOUD_SAVE_DIR='0',
               TOTK_SLOT_PURPOSE='原生启动验证', TOTK_PROFILE_DIR=str(run / 'profile'),
               TOTK_GAME_SLOT_DIR=str(ROOT / 'analysis/game-slot'),
               TOTK_SHARED_FONTS=str(ROOT / 'extracted/firmware/shared-fonts'),
               TOTK_SHADER_CACHE=str(cache), TOTK_INPUT_FILE=str(commands),
               TOTK_GPU_ALLOW_SUBMIT='1', TOTK_GPU_WIDEN='1', TOTK_GPU_BLOCKRT='1',
               TOTK_GPU_MIDCLEAR='1', TOTK_GPU_BUDGET_MB='2048',
               TOTK_MFX_UPSCALE='0', TOTK_ASSUME_FOCUS='1', TOTK_WINDOW_SIZE='1280x720')
    log = run / 'boot.log'
    result = {'run': str(run), 'log': str(log), 'input': str(commands)}
    with log.open('x') as output:
        process = subprocess.Popen([str(exe), str(ROOT / 'rewritten/base'), 'boot'],
                                   cwd=ROOT, env=env, stdout=output,
                                   stderr=subprocess.STDOUT, start_new_session=True)
        result['pid'] = process.pid
        print(json.dumps(result, ensure_ascii=False), flush=True)
        start = time.monotonic()
        next_shot = 1
        pressed = False
        try:
            while process.poll() is None:
                elapsed = time.monotonic() - start
                # 用户真实接管时，停止自动输入和定时关闭。
                if '[input] user input (' in log.read_text(errors='replace'):
                    result['status'] = '用户接管；进程仍在运行，不作验证结论'
                    result['exit_code'] = None
                    break
                if elapsed >= args.seconds:
                    stop_group(process)
                    result['status'] = '观察期结束；已关闭测试进程，不等于可玩'
                    result['exit_code'] = 124
                    break
                if elapsed >= next_shot:
                    with commands.open('a') as f:
                        f.write(f'shot {run / ("frame-%03d.png" % next_shot)}\n')
                    next_shot += 15
                if args.press_a_at is not None and not pressed and elapsed >= args.press_a_at:
                    with commands.open('a') as f:
                        f.write('key 38 120\n')
                    pressed = True
                time.sleep(0.5)
            else:
                code = process.returncode
                result['status'] = '游戏进程退出'
                result['exit_code'] = code if code >= 0 else 128 - code
                # 清理同一测试进程组内可能遗留的着色器子进程。
                stop_group(process)
        except BaseException:
            stop_group(process)
            raise
    result['screenshots'] = [str(p) for p in sorted(run.glob('frame-*.png'))]
    (run / 'result.json').write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n')
    print(json.dumps(result, ensure_ascii=False), flush=True)
    return result['exit_code'] or 0


if __name__ == '__main__':
    raise SystemExit(main())
