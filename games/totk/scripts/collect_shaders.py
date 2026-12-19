#!/usr/bin/env python3
"""Merge the shaders and render pipelines players' apps contributed into each game's shader list
(games/<game>/assets/shader_list.tsv).

A player's game writes the shaders and pipelines its list lacks to a contribution file
(third_party/d2r_gfx/gfx/nvn/totk_shader_contrib.h), and the app sends that file's rows over HTTPS to the shader inbox
(totk_contrib_upload.h; MacNativeGamesWeb/shader-inbox, a project of its own: a Vercel function and a database), which
keeps each row once per game with the installs and game versions that sent it. This is the only way contributions come
in (user 2026-11-12: the GitHub issues players used to attach the file to are no longer read). --inbox <url> merges the
rows the inbox holds; --mark-inbox <ref> (with --apply, after the lists are committed) tells the inbox those rows are done.
The inbox's admin token is read from SHADER_INBOX_TOKEN. --file <game>=<path> merges a contribution file at hand the same
way (2026-11-18, user: "搜集 issue里的": players of older apps still post the file with their reports; it is fetched by
hand, this script reads only the files it is given); <game> auto names the game whose keys hold most of the file's shaders.

Which list a row goes to is decided by what it names, never by who sent it (user 2026-11-12: "根治"). A shader key is the
SHA-256 of a shader's control section and code (the runtime's), so the keys a game's files hold say which game a shader is
of. Each game's keys come from its prepared seeds (--seed <seed folder>, their shader-keys.json) and, for a game whose seeds
do not name every shader it plays, from what its list already names. The game the app named is only the default:
  1. a row whose every shader that game holds is that game's;
  2. else a row exactly one other game holds every shader of is that game's (a file can hold another game's rows);
  3. else a row several other games hold is left out: no one can tell whose it is;
  4. else (no game holds it) it is the named game's, a shader new to its list, unless the named game's seeds name every
     shader the game has (COMPLETE): a row outside them is not that game's, whoever sent it, and is set aside.
2026-11-11: an Ocarina of Time install sent 418 Tears of the Kingdom pipelines (414 of them byte for byte in Tears of the
Kingdom's list), and the merge, trusting the app's game, put them in Ocarina of Time's list. A COMPLETE game's list is
checked whole as well: rows outside its seeds leave it with --apply (to the game that holds them, when one does).

A Switch 2 game's keys follow a named rule (nvn_ctl.h NVN2_KEY_RULE); an app made before the rule sends keys of the older
one, which name a shader of the lists only where both rules give it one key. What a row names comes first there too
(merge_switch_2): a row whose shaders a Switch 2 game of the lists' rule holds is taken whatever app sent it; only for a
row none of them holds does the app's build decide (current rule, older rule, or a build that says neither).

A row the merge does not take is set aside in the inbox with its reason (ASIDE: an older shader key rule, several games'
shaders, or no game's), out of the rows waiting to merge, and looked at again in every merge: a seed or a rule since may
place it (2026-11-30: 306 Ocarina of Time and 239 Bananza rows of an older key rule had stayed "waiting" for weeks).

Rows the built-in variants of a seed of the same game serve are dropped (the list keeps only non-default variants; user
2026-10-22). Every game keeps its own list (user 2026-10-28: "每个游戏支持自己的着色器清单 收到自己游戏里 不要混了");
games with their own shader_list.py (OWN_SCRIPT) merge through its "merge", which keeps rows this one does not know (mesh
pipelines) and each pipeline's bind state.

usage: collect_shaders.py --inbox <url> --seed <seed folder> ... [--keys <game>=<file> ...] [--apply] [--mark-inbox <ref>]"""
import argparse
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

TOTK = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOTK / 'scripts'))
from shader_list import KEY, NAME, PIPELINE, VARIANT, ShaderList, answers_suffix, canonical, listed_answers, pipeline_key, unpack_key, warm_row  # noqa: E402
from prepare_shader_seed import builtin_serves  # noqa: E402
from ns2_shader_corpus import KEY_RULE, KEY_RULE_HEADER, OLDER_KEY_RULES, list_key_rule  # noqa: E402

TITLES = {'tmnt': "Teenage Mutant Ninja Turtles: Shredder's Revenge", 'totk': 'Tears of the Kingdom', 'botw': 'Breath of the Wild', 'odyssey': 'Super Mario Odyssey',
          'ssbu': 'Super Smash Bros. Ultimate', 'wonder': 'Super Mario Bros. Wonder', 'mvdk': 'Mario vs. Donkey Kong',
          'dkb': 'Donkey Kong Bananza', 'pokopia': 'Pokémon Pokopia', 'oot': 'Ocarina of Time',
          'acnh': 'Animal Crossing: New Horizons',   # games/acnh's list (2026-12-10): its warm-up lists and pipeline archive read it
          'fefw': "Fire Emblem: Fortune's Weave",   # games/fefw (PR #2471): its own list tools, like Ocarina of Time's
          'mk8dx': 'Mario Kart 8 Deluxe',   # games/mk8dx's seed reads its list; not games/rdr's (its seed takes its own rules)
          'splr': 'Splatoon Raiders',
          'totk2': 'Tears of the Kingdom (Switch 2 Edition)',   # games/totk2: the totk runtime built as a Switch 2 game (tk2)
          'botw2': 'Breath of the Wild (Switch 2 Edition)'}   # games/botw2: the same runtime (bw2)
# Each game's list, by the game's id in the inbox (its lib/validate.js GAMES and the apps' GAME_INBOX_ID)
GAMES = {game: TOTK.parent / game / 'assets/shader_list.tsv' for game in TITLES}
GAMES['totk'] = TOTK / 'assets/shader_list.tsv'
# Games whose prepare_shader_seed.py builds a seed this script can drop default variants with (builtin_serves)
SEEDED = ('totk', 'botw')
# Games whose seeds name every shader key of their files (shader_key_scope over the whole RomFS): a row outside them is not
# theirs. 2026-11-12: all 5,784 rows Ocarina of Time installs sent in a round were inside its seed. Not Tears of the Kingdom
# or Breath of the Wild: 4,851 of 14,554 rows from 1.4.3 and 756 of 1,028 from 1.9.0 named shaders outside their seeds,
# of no other game either, so their seeds miss shaders the games play.
# Switch 2 games (prepare_ns2_seed.py): their shader-keys.json names only the shaders the seed translated; their
# game-shader-keys.json names every shader the corpus finds in the game's files (user 2026-11-12: "做a"). That makes
# Bananza COMPLETE: all 213 shader keys its installs sent were among its 22,854. Not Pokopia yet: of the 333 keys its
# installs sent (2026-11-11) only 24 were among the 131,090 its corpus finds, in no other game's either, and its game
# files are pinned (expected-v2.0.1.json), so the corpus misses shaders the game uses; its keys still name its rows.
NS2_VERSIONS = {'dkb': 'dkb', 'pkp': 'pokopia', 'tk2': 'totk2', 'bw2': 'botw2', 'splr': 'splr'}
COMPLETE = ('oot', 'dkb')
IDENTITY = 'game-shader-keys.json'
SEED_GAMES = SEEDED + COMPLETE   # the games --seed and --keys can name
# Games whose own shader_list.py merges a file into their list (its "merge"): Ocarina of Time's list has rows this script does
# not know (M, mesh pipelines) and keeps the bind state (A row) of every pipeline it names, which only a whole file gives.
OWN_SCRIPT = {'oot': TOTK.parent / 'oot/scripts/shader_list.py', 'fefw': TOTK.parent / 'fefw/scripts/shader_list.py'}
_MODULES = {}
# Why the merge sets an inbox row aside (the inbox's ASIDE_REASONS, MacNativeGamesWeb shader-inbox/lib/store.js): its keys
# follow an older shader key rule than the game's lists; several games hold its shaders; no game here holds them.
OLD_RULE, SHARED, UNRECOGNIZED = 'old-key-rule', 'shared', 'unrecognized'
# Builds that keyed a game's shaders by another game's rule: (the commit that began it, the commit that ended it). Ocarina
# of Time built the shared graphics layer from f8b7dfbd (2026-11-13 00:46) and took Bananza's and Pokopia's rule with it
# (nvn_ctl.h) until 6dd9ab5c (02:59) gave it its own back. All 306 of its rows the inbox still held on 2026-11-30 came from
# one install of d763c68, between the two.
FOREIGN_RULE_BUILDS = {'oot': ('f8b7dfbddb55d09c32318009df3b3e4300398b8c', '6dd9ab5cb678366f082ff0e4a80c59a7b825b855')}


def own_module(game):
    """A game's own shader_list.py (OWN_SCRIPT), loaded once."""
    if game not in _MODULES:
        spec = importlib.util.spec_from_file_location(f'{game}_shader_list', OWN_SCRIPT[game])
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        _MODULES[game] = module
    return _MODULES[game]


def load_list(game, path):
    """A game's list, read by its own shader_list.py when it has one (OWN_SCRIPT), else by this one's."""
    return own_module(game).ShaderList.load(path) if game in OWN_SCRIPT else ShaderList.load(path)


def contribution_items(text):
    """([(line, item)], lines dropped) from a contribution's text: item ('V', (key, canonical deps)) for a shader and its
    bind state, ('P', warm row) for a pipeline (R, B with its border recipe, T with its tile reads, C a compute pipeline,
    M a mesh pipeline with its task shader or '-'; nvn_mtl.m pso_contribute); each item once, with the first line that
    gave it. Comments and blank lines are not counted. C and M since 2026-11-30: the runtime contributed neither and this
    dropped both (97 of the 100 mesh pipelines one Mac had drawn were in no list)."""
    items, seen, dropped = [], set(), 0
    for line in text.splitlines():
        if not line.strip() or line.startswith('#'):
            continue
        fields = line.split('\t')
        item = None
        if fields[0] in ('R', 'B', 'T', 'C'):
            row = warm_row(fields)
            item = ('P', row) if row else None
        elif fields[0] == 'M':
            item = ('P', mesh_row(fields))
            item = item if item[1] else None
        elif len(fields) == 3 and fields[0] == 'V' and KEY.match(fields[1]):
            try:
                deps = canonical(json.loads(fields[2]))   # None: not a bind state the translator takes
            except ValueError:
                deps = None
            item = ('V', (fields[1], deps)) if deps is not None else None
        if item is None:
            dropped += 1
        elif item not in seen:
            seen.add(item)
            items.append((line, item))
    return items, dropped


def mesh_row(fields):
    """('M', task variant or '-', key as hex) from an M row's fields (the runtime writes it hex, a list keeps it packed),
    as Ocarina of Time's shader_list.py warm_row reads it; None when it is not one."""
    if len(fields) < 3 or not (fields[1] == '-' or VARIANT.match(fields[1])):
        return None
    key = unpack_key(fields[2])
    return ('M', fields[1], pipeline_key(key)) if PIPELINE.match(key) else None


def key_source(spec):
    """(game, shader keys, complete) from a prepared seed folder or from "<game>=<file>" (a JSON list of keys, or a
    shader-keys.json). complete: the keys are every shader the game ships. A seed folder's game-shader-keys.json (a Switch 2
    game's, prepare_ns2_seed.py) is that, checked against its shader-keys.json (the same version and game files); a
    shader-keys.json is that for the games whose prepare_shader_seed.py scans the whole RomFS, not for a Switch 2 game's,
    which names only what its seed translated. A seed without shader-keys.json (made before 2026-10-22, its variants are
    the startup shaders only) cannot tell a key's game: ValueError."""
    game, _, path = spec.partition('=') if '=' in spec else ('', '', spec)
    if game and game not in SEED_GAMES:
        raise ValueError(f'{spec}: the game is one of {", ".join(SEED_GAMES)}')
    p, identity, folder = Path(path), None, None
    if p.is_dir():
        folder = p
        if (p / IDENTITY).is_file():
            identity = json.loads((p / IDENTITY).read_text())
        p = p / 'shader-keys.json'
        if not p.is_file():
            raise ValueError(f'{path}: no shader-keys.json (a seed made before 2026-10-22); prepare the seed again')
    data = json.loads(p.read_text())
    if identity is not None:
        same = ('version', 'source_romfs_sha256')
        if not isinstance(data, dict) or any(identity.get(k) != data.get(k) for k in same):
            raise ValueError(f'{path}: {IDENTITY} is of other game files than its shader-keys.json')
        data = identity
    keys = data['keys'] if isinstance(data, dict) else data
    version = data.get('version', '') if isinstance(data, dict) else ''
    if not game:
        game = ('botw' if version.startswith('botw') else 'oot' if version == 'oot' else NS2_VERSIONS.get(version)
                or ('totk' if version.startswith('v') else ''))
        if not game:
            raise ValueError(f'{path}: the version does not say which game; give it as <game>=<file>')
    if folder is not None and game in NS2_VERSIONS.values():
        # with or without its game-shader-keys.json: these keys place inbox rows whatever app sent them
        # (held_under_the_rule), and with keys of another rule they and the lists would name no shader in common
        manifest = folder / 'seed-manifest.json'
        rule = json.loads(manifest.read_text()).get('shader_key_rule') if manifest.is_file() else None
        if rule != KEY_RULE:
            raise ValueError(f'{path}: a seed of shader key rule {rule or "(none recorded)"}, the lists use {KEY_RULE}: '
                             'make the seed again (update_runtime.py --seed)')
    if not all(isinstance(k, str) and KEY.match(k) for k in keys):
        raise ValueError(f'{path}: not a list of shader keys')
    return game, set(keys), identity is not None or game not in NS2_VERSIONS.values()


def pipeline_shaders(row):
    """The shader keys a render pipeline row names: its key leads with the vertex and fragment variants, each a
    NUL-padded "<key>-<suffix>_b" of NAME bytes (shader_list.py)."""
    b = bytes.fromhex(row[1])
    names = [b[i:i + NAME].split(b'\0', 1)[0].decode('ascii', 'replace') for i in (0, NAME)]
    return [n[:64] for n in names if n]


def item_shaders(item):
    """The shader keys a contribution item names (none for a pipeline whose key names no variant): a compute pipeline its
    shader, a mesh pipeline its mesh and fragment shaders and its task shader."""
    kind, value = item
    if kind == 'V':
        return [value[0]]
    if value[0] == 'C':
        return [value[1][:64]]
    if value[0] == 'M':
        return pipeline_shaders(('R', value[2])) + ([value[1][:64]] if value[1] != '-' else [])
    return pipeline_shaders(value)


def row_shaders(game, row):
    """The shader keys a warm row of a game's list names: every kind its own shader_list.py knows (S, C, M too)."""
    if game in OWN_SCRIPT:
        return [n[:64] for n in own_module(game).row_variants(row)]
    return pipeline_shaders(row) if row[0] in ('R', 'B', 'T') else []


def list_keys(game, shared):
    """The shader keys a game's list names (its variants and its pipelines' shaders)."""
    return {key for key, _ in shared.variants} | {s for row in shared.warm for s in row_shaders(game, row)}


def owner(shaders, named, keys):
    """The game a row of these shaders goes to when the app named `named` (see the module's text): (game, why) with why
    'named', 'other', or game None with why 'shared' (several other games hold it) or 'outside' (no game holds it and the
    named game's seeds name all its shaders)."""
    if not shaders:
        return (None, 'outside') if named in COMPLETE else (named, 'named')
    holders = [g for g, k in keys.items() if all(s in k for s in shaders)]
    if named in holders:
        return named, 'named'
    if len(holders) == 1:
        return holders[0], 'other'
    if holders:
        return None, 'shared'
    return (None, 'outside') if named in COMPLETE else (named, 'named')


def merge_own_texts(texts, game, shared):
    """Texts for a game with its own merge (OWN_SCRIPT), each through the game's shader_list.py as its "merge" command:
    (rows, new rows, warm rows naming bind states no file gives)."""
    size = lambda: len(shared.variants) + len(shared.warm) + len(shared.locators)
    rows = new = refused = 0
    for text in texts:
        before, refused_before = size(), shared.refused
        with tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False) as f:
            f.write(text)
        try:
            shared.add_rows(f.name, 'm')
        finally:
            os.unlink(f.name)
        rows += sum(1 for line in text.splitlines() if line and not line.startswith('#'))
        new += size() - before
        refused += shared.refused - refused_before
    return rows, new, refused


def merge_items(game, items, lists, seeds):
    """Merge one game's items into its list: its report part."""
    shared = lists[game]
    if game in OWN_SCRIPT:
        rows, new, refused = merge_own_texts(['\n'.join(line for line, _ in items) + '\n'], game, shared)
        return (f'{game} {rows} rows ({new} new'
                + (f', {refused} warm rows naming bind states no file gives' if refused else '') + ')')
    variants = {value for (_, (kind, value)) in items if kind == 'V'}
    # a mesh pipeline is Ocarina of Time's: the shared shader_list.py cannot keep an M row, so only a game with its own
    # merge (OWN_SCRIPT, above) takes one
    meshes = sum(1 for (_, (kind, value)) in items if kind == 'P' and value[0] == 'M')
    pipes = [value for (_, (kind, value)) in items if kind == 'P' and value[0] != 'M']
    builtin = {r for r in variants if any(builtin_serves(s, *r) for s in seeds.get(game, []))}
    new = (variants - builtin) - shared.variants
    for key, deps in variants - builtin:
        shared.add_variant(key, deps)
    for _, deps in builtin:   # the bind states of the variants a seed serves (no V row): the list keeps them as A rows
        answers = listed_answers(deps)
        shared.answers[answers_suffix(answers)] = answers
    # Every game's list keeps the bind state of every variant its pipelines name (shader_list.py A rows): a row naming
    # one no file gave stops packaging in resolve (2026-11-11, #2020: two such rows in Pokopia's list).
    refused = [row for row in pipes if not shared.knows(row)]
    new_pipes = [row for row in pipes if row not in shared.warm and row not in refused]
    for row in new_pipes:
        shared.add_warm(row, 'm')
    return (f'{game} {len(variants)} rows ({len(new)} new, {len(builtin)} default dropped), '
            f'{len(pipes)} pipeline rows ({len(new_pipes)} new'
            + (f', {len(refused)} naming bind states the file does not give: an older game version wrote it' if refused else '')
            + ')' + (f'; {meshes} mesh rows left out (only a game with its own merge keeps them)' if meshes else ''))


def merge_text(label, text, named, lists, keys, seeds):
    """merge_rows under a label: (report line, {line of the text not taken: why})."""
    report, left = merge_rows(text, named, lists, keys, seeds)
    return label + '; ' + report, left


def merge_rows(text, named, lists, keys, seeds):
    """Merge one contribution text the app of game `named` sent: (its report, {line not taken: why}, SHARED or
    UNRECOGNIZED)."""
    items, dropped = contribution_items(text)
    to, left, counts = {}, {}, {'other': 0, 'shared': 0, 'outside': 0}
    for line, item in items:
        game, why = owner(item_shaders(item), named, keys)
        if why in counts:
            counts[why] += 1
        if game is None:
            left[line] = SHARED if why == 'shared' else UNRECOGNIZED
            continue
        to.setdefault(game, []).append((line, item))
    parts = [merge_items(game, game_items, lists, seeds) for game, game_items in to.items()]
    for game in to:
        if game not in COMPLETE:   # what a game without a full seed merged names its shaders for later rows
            keys[game] |= list_keys(game, lists[game])
    line = (('; '.join(parts) or 'nothing')
            + (f'; {counts["other"]} rows of another game\'s shaders went to it' if counts['other'] else '')
            + (f'; {counts["shared"]} rows several games share (set aside)' if counts['shared'] else '')
            + (f'; {counts["outside"]} rows of shaders no game here has and outside {named}\'s full seed (set aside)'
               if counts['outside'] else '')
            + (f'; {dropped} lines dropped' if dropped else ''))
    return line, left


def foreign_rows(game, shared, seed_keys):
    """The rows of a COMPLETE game's list naming a shader outside its seeds: (variants, warm rows)."""
    variants = {v for v in shared.variants if v[0] not in seed_keys}
    warm = [row for row in shared.warm if any(s not in seed_keys for s in row_shaders(game, row))]
    return variants, warm


def drop_foreign(game, lists, keys, seed_keys):
    """Take a COMPLETE game's rows outside its seeds out of its list; a pipeline exactly one other game holds every
    shader of goes to that game's list when that list knows its bind states. Returns the report line, or '' when clean."""
    shared = lists[game]
    variants, warm = foreign_rows(game, shared, seed_keys)
    if not variants and not warm:
        return ''
    moved = 0
    for row in warm:
        del shared.warm[row]
        holders = [g for g, k in keys.items() if g != game and all(s in k for s in row_shaders(game, row))]
        other = lists[holders[0]] if len(holders) == 1 else None
        if other is not None and row[0] in ('R', 'B', 'T') and other.knows(row):
            moved += row not in other.warm
            other.add_warm(row, 'm')
    shared.variants -= variants
    return (f'{game}: {len(variants)} variants and {len(warm)} pipeline rows of its list named shaders outside its full seed: '
            f'taken out ({moved} new to the game that holds them)')


def curl_json(url, token, payload=None):
    """One HTTPS call with the system curl (python.org's Python has no CA certificates until its Install Certificates runs):
    the parsed JSON answer. The token goes in a header file only this user can read, never on the command line."""
    with tempfile.TemporaryDirectory() as tmp:
        header = Path(tmp) / 'h'
        fd = os.open(header, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, 'w') as f:
            f.write(f'Authorization: Bearer {token}\nContent-Type: application/json\n')
        cmd = ['/usr/bin/curl', '-sS', '--max-time', '120', '-H', f'@{header}', '-w', '\n%{http_code}']
        if payload is not None:
            body = Path(tmp) / 'b'
            body.write_text(json.dumps(payload))
            cmd += ['-X', 'POST', '--data-binary', f'@{body}']
        run = subprocess.run(cmd + [url], capture_output=True, text=True)
    if run.returncode:
        raise ValueError(f'{url}: curl failed ({run.returncode}): {run.stderr.strip()[:200]}')
    text, _, code = run.stdout.rpartition('\n')
    try:
        answer = json.loads(text)
    except ValueError:
        raise ValueError(f'{url}: HTTP {code}, not JSON') from None
    if not code.startswith('2') or not answer.get('success'):
        raise ValueError(f'{url}: HTTP {code} {answer.get("error")}')
    return answer['data']


INBOX_PAGE = 5000   # rows per export request (the inbox's lib/handlers.js allows up to 20,000)


def inbox_call(base, token, path, payload=None):
    """One call to the shader inbox's admin API: its data, or ValueError with the server's reason."""
    return curl_json(f"{base.rstrip('/')}{path}", token, payload)


def inbox_pending(base, token, game):
    """Every row of a game the inbox holds and no merge has taken: the new ones and those an earlier merge set aside (looked
    at again), in the inbox's order: [{id, kind, body, players, versions, builds, sources, platforms, aside}], aside the
    reason a row was set aside (None: a new row; no aside at all: an inbox that cannot set rows aside, which answers with
    its new rows whatever the status asked, so a row is kept once)."""
    rows = {}
    for status in ('new', 'aside'):
        after = 0
        while True:
            data = inbox_call(base, token, f'/v1/export?game={game}&status={status}&after={after}&limit={INBOX_PAGE}')
            for row in data['rows']:
                rows.setdefault(row['id'], row)
            if not data['next']:
                break
            after = data['next']
    return sorted(rows.values(), key=lambda row: int(row['id']))


NVN_CTL = TOTK / 'third_party/d2r_gfx/gfx/nvn/nvn_ctl.h'
_BUILD_RULE = {}
_HAS_COMMIT = {}
_OLDER_KEYS = {}


def key_rule_commit():
    """The commit that made KEY_RULE the runtime's Switch 2 shader key rule (nvn_ctl.h NVN2_KEY_RULE), or None while it is
    not committed."""
    out = subprocess.run(['git', '-C', str(TOTK), 'log', '--format=%H', '-S', f'#define NVN2_KEY_RULE "{KEY_RULE}"', '--',
                          str(NVN_CTL)], capture_output=True, text=True)
    commits = out.stdout.split() if out.returncode == 0 else []
    return commits[-1] if commits else None


def build_rule(build, since):
    """Whether an app made from source commit `build` (its MNGSourceCommit, the inbox's app_build) names Switch 2 shaders
    by KEY_RULE: 'yes' (`since` is among its commits), 'no' (a commit of this repository without it) or 'unknown' (not a
    commit here: a fork, a build outside git, or the rule not committed yet)."""
    if (build, since) not in _BUILD_RULE:
        found = 128
        if since and re.fullmatch(r'[0-9a-f]{7,40}', build or ''):
            found = subprocess.run(['git', '-C', str(TOTK), 'merge-base', '--is-ancestor', since, build],
                                   capture_output=True).returncode
        _BUILD_RULE[build, since] = {0: 'yes', 1: 'no'}.get(found, 'unknown')
    return _BUILD_RULE[build, since]


def sent_under(row, since):
    """What the apps that sent a Switch 2 row say of the rule of its keys, over its senders: 'yes' (KEY_RULE), 'no'
    (an older rule) or 'unknown'. A sender names the rule its contribution file was written with (apps since 2026-11-25:
    the file's "# Shader key rule:" line, totk_shader_contrib.h; the inbox's export pairs it with the build in sources,
    [build, rule]): that is the row's rule, whatever build sent it. A name that is neither KEY_RULE nor one of
    OLDER_KEY_RULES (a fork's rule, or the next one before the lists move to it) says nothing here: 'unknown', so the row
    waits instead of being marked done for good. A sender that named no rule is placed by its build (build_rule), a
    guess: a row an older app wrote goes out under the newer app's build once the player updates. An export without
    sources (an inbox before 2026-11-25) has only builds."""
    sources = row.get('sources') or [[build, None] for build in row.get('builds') or []]
    named = lambda rule: 'yes' if rule == KEY_RULE else 'no' if rule in OLDER_KEY_RULES else 'unknown'
    return {named(rule) if rule else build_rule(build, since) for build, rule in sources}


def held_under_the_rule(body, keys):
    """Whether an inbox row names shaders and, for each thing it names, one Switch 2 game of the lists' key rule holds
    every shader of it. Those games' keys are of KEY_RULE (key_source refuses a seed of another rule, main a list of
    another). Each rule hashes the same bytes of a shader, some fixed control fields as zero, so two rules give a shader
    one key only where the fields they differ in are zero: a key these games hold names that shader whatever rule the
    sending app follows. Another game's keys say nothing here: Ocarina of Time's follow the rule Bananza and Pokopia left
    (nvn_ctl.h), and its seed records none."""
    items, dropped = contribution_items(body)
    if not items or dropped:
        return False
    ruled = [keys[game] for game in NS2_VERSIONS.values()]
    named = [item_shaders(item) for _, item in items]
    return all(shaders and any(all(s in k for s in shaders) for k in ruled) for shaders in named)


def older_rule_keys(game):
    """The shader keys a Switch 2 game's list named just before the lists moved to KEY_RULE (its list at the parent of
    key_rule_commit, from git): keys of the older rule. Empty when the rule is not committed or the list did not exist."""
    if game not in _OLDER_KEYS:
        since, found = key_rule_commit(), set()
        if since:
            path = GAMES[game].relative_to(TOTK.parents[1]).as_posix()
            out = subprocess.run(['git', '-C', str(TOTK), 'show', f'{since}^:{path}'], capture_output=True, text=True)
            if out.returncode == 0:
                with tempfile.TemporaryDirectory() as folder:
                    old = Path(folder) / 'shader_list.tsv'
                    old.write_text(out.stdout)
                    found = list_keys(game, load_list(game, old))
        _OLDER_KEYS[game] = found
    return _OLDER_KEYS[game]


def held_by_the_older_rule(game, body):
    """Whether every thing an inbox row names is of shaders the game's list named under the older key rule
    (older_rule_keys): a row an app of that rule sent, whatever its build says. 2026-11-30: 239 Bananza rows from iPhones
    (build "1", no commit) had waited since 2026-11-12; all 235 of their keys were in that list, none in today's."""
    items, dropped = contribution_items(body)
    older = older_rule_keys(game)
    named = [item_shaders(item) for _, item in items]
    return bool(items) and not dropped and all(shaders and all(s in older for s in shaders) for shaders in named)


def has_commit(build, commit):
    """Whether an app made from source commit `build` has `commit`: True, False, or None (no commit here)."""
    if (build, commit) not in _HAS_COMMIT:
        found = 128
        if re.fullmatch(r'[0-9a-f]{7,40}', build or ''):
            found = subprocess.run(['git', '-C', str(TOTK), 'merge-base', '--is-ancestor', commit, build],
                                   capture_output=True).returncode
        _HAS_COMMIT[build, commit] = {0: True, 1: False}.get(found)
    return _HAS_COMMIT[build, commit]


def of_a_foreign_rule(game, row):
    """Whether every app that sent a row keyed the game's shaders by another game's rule (FOREIGN_RULE_BUILDS): a build
    with the first commit and not the last, naming no rule (the apps that name theirs came later)."""
    window = FOREIGN_RULE_BUILDS.get(game)
    sources = row.get('sources') or [[build, None] for build in row.get('builds') or []]
    return bool(window and sources) and all(
        rule is None and has_commit(build, window[0]) is True and has_commit(build, window[1]) is False
        for build, rule in sources)


def merge_switch_2(game, pending, lists, keys, seeds):
    """Merge a Switch 2 game's inbox rows, whose keys follow a named rule (nvn_ctl.h NVN2_KEY_RULE): (report line, ids of
    the rows done). What a row names comes before its app's build (2026-11-25: 1,812 Bananza and 157 Pokopia rows had
    stayed in the inbox for a build that is no commit here: the CFBundleVersion an app without MNGSourceCommit reports,
    an iPhone's "1", a fork's commit; 1,571 and 157 of them named only shaders their game holds), and the rule an app
    names comes before its build (sent_under):
      1. the rows an app of the current rule sent are merged first: what they bring names the game's shaders for the rest;
      2. a row the rule's games hold (held_under_the_rule) is merged whatever app sent it;
      3. a row only apps of an older rule sent, of shaders none of them holds, names nothing: set aside (OLD_RULE);
      4. a row of apps this repository cannot place (a fork, a build outside git, an export without builds), of shaders
         none of them holds: of the older rule when the game's list named them all under it (held_by_the_older_rule),
         else set aside as UNRECOGNIZED: a new shader of the game or a key of another rule, nothing says which.
    (report line, ids of the rows merged, {id of a row set aside: why})."""
    since = key_rule_commit()
    rules = [sent_under(row, since) for row in pending]
    text = lambda rows: ''.join(row['body'] + '\n' for row in rows)
    current = [row for row, sent in zip(pending, rules) if 'yes' in sent]
    reports, left = [], {}
    if current:
        report, left = merge_rows(text(current), game, lists, keys, seeds)
        reports.append(report)
    held, old, unknown = [], [], []
    for row, sent in zip(pending, rules):
        if 'yes' not in sent:
            (held if held_under_the_rule(row['body'] + '\n', keys) else old if sent == {'no'} else unknown).append(row)
    if held:
        report, more = merge_rows(text(held), game, lists, keys, seeds)
        reports.append(report)
        left |= more
    older = [row for row in unknown if held_by_the_older_rule(game, row['body'] + '\n')]
    unknown = [row for row in unknown if row not in older]
    taken = {id(row) for row in current + held}
    players = max((row['players'] for row in current + held), default=0)
    label = (f"inbox {game}: {len(taken)} rows (most-sent row from {players} installs)"
             + (f', {len(held)} placed by the shaders they name (their app builds are of an older key rule or not in '
                'this repository)' if held else '')
             + (f', {len(old)} only from apps of an older shader key rule (set aside, not merged)' if old else '')
             + (f', {len(older)} from app builds not in this repository, of shaders its list named under the older key '
                'rule (set aside, not merged)' if older else '')
             + (f', {len(unknown)} from app builds not in this repository, of shaders no game here holds '
                '(set aside)' if unknown else ''))
    ids = [row['id'] for row in pending if id(row) in taken and row['body'] not in left]
    aside = {row['id']: left[row['body']] for row in pending if id(row) in taken and row['body'] in left}
    aside |= {row['id']: OLD_RULE for row in old + older} | {row['id']: UNRECOGNIZED for row in unknown}
    return label + '; ' + ('; '.join(reports) or 'nothing'), ids, aside


def merge_inbox(base, token, lists, keys, seeds):
    """The inbox's rows of every game here: [(report line, game, ids of the rows merged, {id of a row set aside: why})].
    Only what changes is returned: a row an earlier merge set aside for the same reason is not set aside again. An inbox
    that cannot set rows aside (its rows have no aside) is not asked to: its mark would take them for merged. A game whose
    export failed takes none."""
    done = []
    # games without seeds first: what they merge names their shaders for the rows the other games' apps sent
    for game in sorted(GAMES, key=lambda g: (g in SEED_GAMES, g)):
        try:
            pending = inbox_pending(base, token, game)
        except (OSError, ValueError) as error:
            done.append((f'inbox {game}: {error}', game, [], {}))
            continue
        if not pending:
            continue
        if game in NS2_VERSIONS.values():   # their keys follow a named rule: by what a row names, then by its app's build
            line, ids, aside = merge_switch_2(game, pending, lists, keys, seeds)
        else:
            players = max(r['players'] for r in pending)
            line, left = merge_text(f"inbox {game}: {len(pending)} rows (most-sent row from {players} installs)",
                                    ''.join(r['body'] + '\n' for r in pending), game, lists, keys, seeds)
            ids = [r['id'] for r in pending if r['body'] not in left]
            aside = {r['id']: OLD_RULE if left[r['body']] == UNRECOGNIZED and of_a_foreign_rule(game, r) else left[r['body']]
                     for r in pending if r['body'] in left}
            foreign = sum(1 for why in aside.values() if why == OLD_RULE)
            if foreign:
                line += f"; {foreign} of them from builds that keyed {game}'s shaders by another game's rule (old key rule)"
        before = {r['id']: r.get('aside') for r in pending}
        aside = {i: why for i, why in aside.items() if before[i] != why}
        if aside and any('aside' not in r for r in pending):
            line += f'; the inbox cannot set rows aside yet (deploy the site): {len(aside)} rows stay waiting'
            aside = {}
        done.append((line, game, ids, aside))
    return done


def mark_inbox(base, token, inbox, ref):
    """Tell the inbox what a merge did: the rows merged (done, with the merge's commit) and the rows set aside, one call
    per reason."""
    for _, game, ids, aside in inbox:
        calls = [({}, ids)] + [({'aside': why}, [i for i, w in aside.items() if w == why]) for why in sorted(set(aside.values()))]
        for extra, chosen in calls:
            for start in range(0, len(chosen), 50000):
                data = inbox_call(base, token, '/v1/mark', {'game': game, 'ids': chosen[start:start + 50000], 'ref': ref, **extra})
                what = f"set aside ({extra['aside']}, {ref})" if extra else f'marked done ({ref})'
                print(f"inbox {game}: {data['marked']} rows {what}")


def file_game(text, keys):
    """The game whose keys hold the most of a contribution text's shaders (its V rows and pipelines), or None when no game
    holds any or two hold as many: the default a file without its game takes (rows still go by owner)."""
    shaders = {s for _, item in contribution_items(text)[0] for s in item_shaders(item)}
    held = sorted(((sum(1 for s in shaders if s in k), g) for g, k in keys.items()), reverse=True)
    if not held or not held[0][0] or (len(held) > 1 and held[1][0] == held[0][0]):
        return None
    return held[0][1]


def merge_files(specs, lists, keys, seeds):
    """Contribution files at hand (--file <game>=<path>, <game> auto: file_game): [report line]."""
    done = []
    for spec in specs:
        game, _, path = spec.partition('=')
        text = Path(path).read_text(errors='replace')
        named = file_game(text, keys) if game == 'auto' else game
        if named not in GAMES:
            done.append(f'file {Path(path).name}: no game ({game}): left out')
            continue
        line, _ = merge_text(f'file {Path(path).name} ({named}{", by its shaders" if game == "auto" else ""})', text,
                             named, lists, keys, seeds)
        done.append(line)
    return done


def save_list(game, shared):
    """Write a game's list. Tears of the Kingdom's and Breath of the Wild's take shader_list.py's header; another game's
    keeps the header its file has (its own translation chain), or gets one naming the game when the list is new."""
    path = GAMES[game]
    if game in SEEDED:
        shared.save(path)
        return
    old = path.read_text().splitlines(keepends=True) if path.exists() else []
    header = ''.join(line for line in old[:next((i for i, line in enumerate(old) if not line.startswith('#')), len(old))])
    header = header or (f'# {TITLES[game]} shader list v1 (games/totk/scripts/shader_list.py; docs/shader-list.md).\n'
                        '# Identifiers and pipeline descriptors only, no game data. Merged from the shader inbox.\n'
                        + (f'{KEY_RULE_HEADER}{KEY_RULE}\n' if game in NS2_VERSIONS.values() else ''))
    path.parent.mkdir(parents=True, exist_ok=True)
    shared.save(path)
    body = [line for line in path.read_text().splitlines(keepends=True) if not line.startswith('#')]
    path.write_text(header + ''.join(body))


def counts(shared):
    """(variants, render pipeline rows) of a list."""
    return len(shared.variants), sum(1 for row in shared.warm if row[0] in 'RBT')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--inbox', default=os.environ.get('SHADER_INBOX_URL'),
                    help='the shader inbox (https://...; default $SHADER_INBOX_URL)')
    ap.add_argument('--seed', action='append', default=[], help='a prepared seed (build/shader-seed/<version>): its '
                    'shader keys, and its built-in variants drop default rows; one for each game version collected')
    ap.add_argument('--keys', action='append', default=[], help='<game>=<file>: more shader keys of a game (a JSON list)')
    ap.add_argument('--file', action='append', default=[], metavar='GAME=PATH',
                    help='a contribution file at hand (an issue\'s attachment); GAME auto: by its shaders')
    ap.add_argument('--apply', action='store_true', help='write the merged rows to the lists')
    ap.add_argument('--mark-inbox', metavar='REF', help='with --apply: tell the inbox the merged rows are done and which '
                    'it set aside, naming the merge (the commit of the lists)')
    args = ap.parse_args()
    token = os.environ.get('SHADER_INBOX_TOKEN', '')
    if not args.inbox or not token:
        ap.error('needs --inbox (or SHADER_INBOX_URL) and SHADER_INBOX_TOKEN (the inbox\'s INBOX_ADMIN_TOKEN)')
    if args.mark_inbox and not args.apply:
        ap.error('--mark-inbox needs --apply')
    keys, seeds, complete = {game: set() for game in GAMES}, {}, {game: set() for game in COMPLETE}
    try:
        for spec in args.seed + args.keys:
            game, found, whole = key_source(spec)
            if game in COMPLETE and not whole:   # a Switch 2 seed packaged before it named every shader
                ap.error(f'{spec}: names only the shaders its seed translated, not every shader of the game '
                         f'(no {IDENTITY}): package {game} again')
            keys[game] |= found
            if game in COMPLETE:
                complete[game] |= found
            if spec in args.seed and game in SEEDED:
                seeds.setdefault(game, []).append(Path(spec))
    except (OSError, ValueError, KeyError) as error:
        ap.error(str(error))
    missing = [g for g in COMPLETE if not complete[g]]
    if missing:   # without its seed the game's rows cannot be told from another game's
        ap.error(f'no seed of {", ".join(missing)} (--seed): its full seed decides which rows are its own')
    for game in NS2_VERSIONS.values():   # a list of another key rule would lose every row to the full seed's check
        if GAMES[game].exists() and list_key_rule(GAMES[game]) != KEY_RULE:
            ap.error(f'{GAMES[game]}: names its shaders by key rule {list_key_rule(GAMES[game]) or "(none said)"}, not '
                     f'{KEY_RULE}: move it with ns2_rekey.py --apply first')
    lists = {game: load_list(game, path) for game, path in GAMES.items()}
    for game in GAMES:   # a full seed is all a COMPLETE game holds; the others hold what their lists name too
        if game not in COMPLETE:
            keys[game] |= list_keys(game, lists[game])
    for game in SEED_GAMES:
        print(f'{game}: {len(keys[game])} shader keys')
    before = {game: counts(s) for game, s in lists.items()}
    state = lambda s: (len(s.variants), len(s.warm), len(s.answers), len(getattr(s, 'locators', ())))
    unchanged = {game: state(s) for game, s in lists.items()}
    for game in COMPLETE:
        line = drop_foreign(game, lists, keys, complete[game])
        if line:
            print(line)
    inbox = merge_inbox(args.inbox, token, lists, keys, seeds)
    for line, *_ in inbox:
        print(line)
    for line in merge_files(args.file, lists, keys, seeds):
        print(line)
    for game, s in lists.items():   # a later source may bring the bind state an earlier one's warm rows name (OoT's own merge)
        took = s.retry_refused() if hasattr(s, 'retry_refused') else 0
        if took:
            print(f'{game}: {took} refused warm rows went in once every source was merged')
    for game in COMPLETE:   # nothing outside the full seed may stay (a bug above shows here, not in a build)
        variants, warm = foreign_rows(game, lists[game], complete[game])
        if variants or warm:
            sys.exit(f'{game}: {len(variants)} variants and {len(warm)} pipeline rows outside its full seed after the merge; '
                     'nothing written')
    for game, s in lists.items():
        print(f'{game} shader list: {before[game][0]} -> {counts(s)[0]} variants, '
              f'{before[game][1]} -> {counts(s)[1]} render pipeline rows')
    if not args.apply:
        print('dry run: nothing written (--apply writes the lists)')
        return
    for game, s in lists.items():
        if state(s) != unchanged[game]:
            save_list(game, s)
            print(f'written: {GAMES[game]}')
    if args.mark_inbox:
        mark_inbox(args.inbox, token, inbox, args.mark_inbox)


if __name__ == '__main__':
    main()
