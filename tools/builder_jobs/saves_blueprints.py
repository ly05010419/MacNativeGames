"""The Saves tab's blueprint actions, for Tears of the Kingdom's 蓝图 settings page (games/totk/runtime/
settings_blueprints.h; user 2026-12-05: "设置里支持 导入cai文件，我要导入我做的 cai文件"; 2026-12-06: "列出自己的蓝图 可以点击
按钮 分享"). The rules are in tools/builder/totk_blueprint.py.

  blueprints(profile=None, folder=None)  the .cai files of the folder (newest first) and the newest slot's history, each
      entry with its sha256 and the game's own picture of it when there is one (picture_file)
  blueprint_export(index, profile=None)  one entry of the newest slot's history, to share: its 6688 bytes (base64), sha256,
      summary and picture_file; read only, so it works while the game runs (the save as last written)
  blueprint_import(file, replace=None, expect=None, profile=None)  the file into the newest slot's history: in place of
      entry `replace` (keeping its place: the page's 导入到 第 N 个; with expect, only while that entry's sha256 is it), or
      else as the newest entry; refused while the game runs (the game
      writes its own history back over it); the slot's two files are backed up first
  blueprint_live_plan(file, state_file, replace=None, expect=None, profile=None)  the file into the running game's
      history (user 2026-12-06: "直接生效"): state_file is a JSON file with the history as the runtime read it from the
      game's memory (games/totk/runtime/blueprint_live.h; 30 blueprints, too big for the command line), the answer what it
      writes there (totk_blueprint_live.plan_live); reads only, for the game that runs

profile is the game's profile folder (the settings page passes TOTK_PROFILE_DIR; the default is the game's own), folder
the blueprints folder (default <data>/blueprints, which the page opens in the Finder)."""
import base64
import json
from pathlib import Path

from tools.builder import saves, totk_blueprint as T, totk_blueprint_live as L
from tools.builder_jobs.tabs import TabError
from tools.builder_jobs.text import t


def _totk(ctx):
    if ctx.spec.id != 'totk':
        raise TabError(t('Blueprints are for Tears of the Kingdom.', '蓝图只支持王国之泪。'))


def _profile(ctx, profile):
    path = Path(profile).expanduser() if profile else ctx.data_dir / 'profile'
    if not (path / 'save').is_dir():
        raise TabError(t(f'{path} has no save folder.', f'{path} 里没有存档文件夹。'))
    return path


def folder_of(ctx, folder=None):
    return Path(folder).expanduser() if folder else ctx.data_dir / 'blueprints'


def blueprints(ctx, profile=None, folder=None):
    _totk(ctx)
    place = folder_of(ctx, folder)
    answer = {'folder': str(place), 'files': T.blueprint_files(place), 'slot': None, 'history': [], 'free': None,
              'default_replace': None}
    try:
        where = _profile(ctx, profile)
        _, slot = T.newest_slot(where)
    except (T.BlueprintError, TabError) as e:
        return {**answer, 'save_error': str(e)}
    return {**answer, 'slot': slot.path.name, 'saved_at': T.saved_at(slot.path), 'history': slot.history(T.icons_of(where)),
            'free': slot.free(), 'default_replace': slot.default_replace()}


def blueprint_export(ctx, index, profile=None):
    _totk(ctx)
    if isinstance(index, bool) or not isinstance(index, int):
        raise TabError('index must be an entry number')
    try:
        where = _profile(ctx, profile)
        _, slot = T.newest_slot(where)
        blueprint = slot.entry(index)
    except T.BlueprintError as e:
        raise TabError(str(e)) from None
    row = next(r for r in slot.history(T.icons_of(where)) if r['index'] == index)
    return {'slot': slot.path.name, 'index': index, 'order': row['order'], 'sha256': row['sha256'],
            'cai': base64.b64encode(blueprint.blob).decode('ascii'), 'picture_file': row.get('picture_file'),
            **blueprint.summary()}


def blueprint_import(ctx, file, replace=None, expect=None, profile=None):
    from tools.builder_jobs.tab_saves import running
    _totk(ctx)
    if replace is not None and (isinstance(replace, bool) or not isinstance(replace, int)):
        raise TabError('replace must be an entry number or null')
    if expect is not None and (replace is None or not isinstance(expect, str)):
        raise TabError('expect is the sha256 of the entry to replace')
    if running(ctx):
        raise TabError(t('The game is running: close it first (it writes its own history back over the save).',
                         '游戏正在运行：先关掉游戏（它会用自己的历史覆盖存档）。'))
    try:
        blueprint = T.read_blueprint(Path(file).expanduser())
        account, slot = T.newest_slot(_profile(ctx, profile))
        if expect is not None and 0 <= replace < T.ENTRIES and slot.history()[replace].get('sha256') != expect:
            raise TabError(t(f'The game saved another blueprint at entry {replace} since: choose where to import again.',
                             f'游戏后来在第 {replace} 条存了别的蓝图：重新选“导入到”。'))
        plan = T.plan_import(account, slot, blueprint, replace)
        backup = T.write_plan(plan, saves.game_backup_root(ctx.home, ctx.spec))
    except (T.BlueprintError, OSError) as e:
        raise TabError(str(e)) from None
    replaced = plan.replaced
    place = plan.progress.array(T.ORDER)[plan.index] + 1
    words = (t(f'Added to {slot.path.name}: entry {place} of the Autobuild history.',
               f'已加进 {slot.path.name}：究极建造历史的第 {place} 个。') if replaced is None or replace is None else
             t(f'Added to {slot.path.name}: entry {place} of the Autobuild history, in place of the one there.',
               f'已加进 {slot.path.name}：替换了究极建造历史的第 {place} 个。'))
    if replaced is not None and replace is None:
        words += t(f' (It took the place of entry {replaced["order"] + 1}.)', f'（换掉了原来的第 {replaced["order"] + 1} 个。）')
    return {'ok': True, 'message': words, 'slot': slot.path.name, 'index': plan.index, 'place': place, 'replaced': replaced,
            'picture': plan.picture, 'backup': str(backup), 'blueprint': blueprint.summary(), 'file': Path(file).name}


def _pictures_taken(profile):
    """The picture numbers the saves use and the cache has; with no save yet (the game in memory only), the cache's."""
    try:
        return T.pictures_in_use(T.account_dir(profile), T.icons_of(profile))
    except (T.BlueprintError, OSError):
        icons = T.icons_of(profile)
        return {int(m.group(1)) for p in (icons.iterdir() if icons.is_dir() else ()) if (m := T.PICTURE_FILE.match(p.name))}


def blueprint_live_plan(ctx, file, state_file, replace=None, expect=None, profile=None):
    _totk(ctx)
    try:
        state = json.loads(Path(state_file).expanduser().read_text())
    except (OSError, ValueError, TypeError) as e:
        raise TabError(t(f'The game\'s history could not be read: {e}', f'读不到游戏里的建造历史：{e}')) from None
    if replace is not None and (isinstance(replace, bool) or not isinstance(replace, int)):
        raise TabError('replace must be an entry number or null')
    if expect is not None and (replace is None or not isinstance(expect, str)):
        raise TabError('expect is the sha256 of the entry to replace')
    where = Path(profile).expanduser() if profile else ctx.data_dir / 'profile'
    try:
        blueprint = T.read_blueprint(Path(file).expanduser())
        plan = L.plan_live(state, blueprint, replace, expect, _pictures_taken(where))
    except T.BlueprintError as e:
        raise TabError(str(e)) from None
    place, replaced = plan['place'], plan['replaced']
    words = (t(f'In the game now: entry {place} of the Autobuild history.', f'已直接放进游戏：究极建造历史的第 {place} 个。')
             if replaced is None or replace is None else
             t(f'In the game now: entry {place} of the Autobuild history, in place of the one there.',
               f'已直接放进游戏：替换了究极建造历史的第 {place} 个。'))
    if replaced is not None and replace is None:   # a full history: the oldest one not kept gave its entry (as the save's import says)
        words += t(f' (It took the place of entry {replaced["order"] + 1}.)', f'（换掉了原来的第 {replaced["order"] + 1} 个。）')
    plan['message'] = words
    plan['file'] = Path(file).name
    return plan
