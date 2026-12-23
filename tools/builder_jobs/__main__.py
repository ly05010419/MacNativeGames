"""python -m tools.builder_jobs classify|checks|apps|tab|reports|ready|tidy|build ... (see __init__.py)."""
import argparse
import json
from pathlib import Path
import sys

HISTORY = Path.home() / 'Library/Application Support/MacNativeGames/Builder/history'


def main(argv):
    ap = argparse.ArgumentParser(prog='python -m tools.builder_jobs')
    sub = ap.add_subparsers(dest='job', required=True)
    c = sub.add_parser('classify', help='what the dropped files are, and the build they make (one JSON object)')
    c.add_argument('paths', nargs='+')
    c.add_argument('--work', help='the work folder the build will use (its extracted fonts count)')
    c.add_argument('--open-fonts', action='store_true', help='a game file without system fonts uses the open-source ones')
    k = sub.add_parser('checks', help="what this Mac still needs (one JSON object)")
    k.add_argument('--work', default=str(Path.home()))
    i = sub.add_parser('apps', help='the game apps on this Mac and the update each needs (one JSON object)')
    i.add_argument('--apps-dir', help="the Launcher's apps folder, looked in besides what macOS knows")
    tb = sub.add_parser('tab', help='a page besides building (settings, mods, controls, storage, saves); one JSON object')
    tb.add_argument('tab')
    tb.add_argument('action')
    tb.add_argument('--app', required=True)
    tb.add_argument('--args', default='')
    sub.add_parser('reports', help='send the waiting build errors and crashes to the site (error_reports.py; one JSON object)')
    sub.add_parser('ready', help='whether this code runs here (ready.py; one JSON object, or what is wrong)')
    sub.add_parser('tidy', help='remove the unpacked codes no game was made with (old_sources.py; one JSON object)')
    b = sub.add_parser('build', help='build; one JSON event per line')
    b.add_argument('request', type=Path)
    b.add_argument('--history', type=Path, default=HISTORY)
    a = ap.parse_args(argv)
    from tools.deps.offline import activate
    activate()   # a released Launcher's offline store (MNG_OFFLINE_STORE): every job and what it starts downloads nothing
    if a.job == 'classify':
        from tools.builder_jobs.classify import report
        print(json.dumps(report(a.paths, a.work, a.open_fonts), ensure_ascii=False))
        return 0
    if a.job == 'checks':
        from tools.builder_jobs.checks import checks
        print(json.dumps({'checks': checks(a.work)}, ensure_ascii=False))
        return 0
    if a.job == 'tab':
        from tools.builder_jobs.tabs import main as tab
        return tab(a.tab, a.action, a.app, a.args)
    if a.job == 'reports':
        from tools.builder_jobs.error_reports import send_pending
        print(json.dumps(send_pending()))
        return 0
    if a.job == 'ready':
        from tools.builder_jobs.ready import ready
        print(json.dumps({'ready': ready()}))
        return 0
    if a.job == 'tidy':
        from tools.builder_jobs.old_sources import tidy
        print(json.dumps({'removed': tidy()}))
        return 0
    if a.job == 'apps':
        from tools.builder_jobs.installed import apps
        print(json.dumps({'apps': apps(a.apps_dir)}, ensure_ascii=False))
        return 0
    from tools.builder_jobs.build_job import main as build
    return build(a.request, a.history)


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
