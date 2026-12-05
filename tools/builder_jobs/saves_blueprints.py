"""The Saves tab's two blueprint actions, for Tears of the Kingdom's 蓝图 settings page (games/totk/runtime/
settings_blueprints.h; user 2026-12-05: "设置里支持 导入cai文件，我要导入我做的 cai文件"). The rules are in
tools/builder/totk_blueprint.py.

  blueprints(profile=None, folder=None)  the .cai files of the folder (newest first) and the newest slot's history
  blueprint_import(file, replace=None, profile=None)  the file as the newest history entry of the newest slot; refused
      while the game runs (the game writes its own history back over it); the slot's two files are backed up first

profile is the game's profile folder (the settings page passes TOTK_PROFILE_DIR; the default is the game's own), folder
the blueprints folder (default <data>/blueprints, which the page opens in the Finder)."""
from pathlib import Path

from tools.builder import saves, totk_blueprint as T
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
        _, slot = T.newest_slot(_profile(ctx, profile))
    except (T.BlueprintError, TabError) as e:
        return {**answer, 'save_error': str(e)}
    return {**answer, 'slot': slot.path.name, 'saved_at': T.saved_at(slot.path), 'history': slot.history(),
            'free': slot.free(), 'default_replace': slot.default_replace()}


def blueprint_import(ctx, file, replace=None, profile=None):
    from tools.builder_jobs.tab_saves import running
    _totk(ctx)
    if replace is not None and (isinstance(replace, bool) or not isinstance(replace, int)):
        raise TabError('replace must be an entry number or null')
    if running(ctx):
        raise TabError(t('The game is running: close it first (it writes its own history back over the save).',
                         '游戏正在运行：先关掉游戏（它会用自己的历史覆盖存档）。'))
    try:
        blueprint = T.read_blueprint(Path(file).expanduser())
        account, slot = T.newest_slot(_profile(ctx, profile))
        plan = T.plan_import(account, slot, blueprint, replace)
        backup = T.write_plan(plan, saves.game_backup_root(ctx.home, ctx.spec))
    except (T.BlueprintError, OSError) as e:
        raise TabError(str(e)) from None
    replaced = plan.replaced
    words = (t(f'Added to {slot.path.name} as the newest Autobuild entry.',
               f'已加进 {slot.path.name}，是究极建造历史的第一条。') if replaced is None else
             t(f'Added to {slot.path.name} as the newest Autobuild entry, in place of entry {replaced["index"]}.',
               f'已加进 {slot.path.name}，是究极建造历史的第一条（替换了第 {replaced["index"]} 条）。'))
    return {'ok': True, 'message': words, 'slot': slot.path.name, 'index': plan.index, 'replaced': replaced,
            'picture': plan.picture, 'backup': str(backup), 'blueprint': blueprint.summary(), 'file': Path(file).name}
