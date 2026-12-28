"""A blueprint into the running game's Autobuild history, with no restart (Tears of the Kingdom 1.4.3 on the Mac; user
2026-12-06: "能不能 不重启 直接生效？" then "直接生效").

The game keeps the history in its game data manager while it runs (games/totk/runtime/blueprint_live.h finds the arrays
there by their names' hashes, the way the game looks them up, and reads and writes them). This module is the import's
decision on those arrays, with the same rules as the save's import (totk_blueprint.plan_import: choose_entry,
order_after, camera_from, next_picture): the runtime hands it the history as it is in memory, it answers what to write.

state (from the runtime): order, favorite, picture (30 each), counter, camera_pos and camera_at (30 [x, y, z]), blobs
(30 base64 strings of 6688 bytes each). The answer: index, place (1 is the newest), replaced (the summary of the entry it
took the place of, or None), order (all 30), camera_pos, camera_at, picture, counter, cai (base64), blueprint (summary).
history_of: the same history in the save's shape, for the page's 导入到 while the game is being played."""
import base64
import hashlib

from tools.builder import totk_blueprint as T

FIELDS = ('order', 'favorite', 'picture', 'counter', 'camera_pos', 'camera_at', 'blobs')


class Changed(T.BlueprintError):
    """The entry to replace holds another blueprint now (the page chose it from an older look at the history)."""


def _ints(values):
    return all(isinstance(x, int) and not isinstance(x, bool) for x in values)


def _vector(v):
    return isinstance(v, list) and len(v) == 3 and all(isinstance(x, (int, float)) and not isinstance(x, bool) for x in v)


def read_state(state):
    """The runtime's state, checked: {order, favorite, picture, counter, camera_pos, camera_at, blobs (bytes)}."""
    if not isinstance(state, dict) or any(k not in state for k in FIELDS):
        raise T.BlueprintError(f'the game\'s history needs {", ".join(FIELDS)}')
    if any(not isinstance(state[k], list) or len(state[k]) != T.ENTRIES for k in FIELDS if k != 'counter'):
        raise T.BlueprintError(f'the game\'s history arrays must have {T.ENTRIES} entries each')
    if not _ints(state['order']) or not _ints(state['picture']) or not _ints([state['counter']]):
        raise T.BlueprintError('order, picture and counter must be integers')
    if not all(isinstance(x, bool) for x in state['favorite']):
        raise T.BlueprintError('favorite must be true or false')
    if not all(_vector(v) for v in state['camera_pos'] + state['camera_at']):
        raise T.BlueprintError('a camera is three numbers')
    try:
        blobs = [base64.b64decode(b, validate=True) for b in state['blobs']]
    except (TypeError, ValueError):
        raise T.BlueprintError('blobs must be base64') from None
    if any(len(b) != T.SIZE for b in blobs):
        raise T.BlueprintError(f'each blob is {T.SIZE} bytes')
    return {**state, 'camera_pos': [tuple(v) for v in state['camera_pos']],
            'camera_at': [tuple(v) for v in state['camera_at']], 'blobs': blobs}


def summary_of(blob):
    """The entry's summary with its sha256, or {error} when it does not read as a blueprint."""
    try:
        return {**T.parse_blueprint(blob).summary(), 'sha256': hashlib.sha256(blob).hexdigest()}
    except T.BlueprintError as e:
        return {'error': str(e)}


def history_of(state, icons=None):
    """The history as the game holds it, in the save's shape (totk_blueprint.Slot.history: index, order, favorite,
    picture, the summary with sha256 for a used entry, picture_file from `icons`), with free and default_replace as the
    page's 导入到 takes them: what 导入 writes into while the game is being played (user 2026-12-06, the page offered
    the newest save's entries while the game held another slot's)."""
    s = read_state(state)
    rows, order = [], T.places(s['order'])
    for i in range(T.ENTRIES):
        row = {'index': i, 'order': order[i], 'favorite': s['favorite'][i], 'picture': s['picture'][i]}
        if row['order'] >= 0 and s['blobs'][i][:6] == T.MAGIC:
            row.update(summary_of(s['blobs'][i]))
            found = T.picture_file(icons, row['picture']) if icons else None
            if found:
                row['picture_file'] = str(found)
        rows.append(row)
    return {'history': rows, 'free': T.free_entry(order), 'default_replace': T.oldest_plain(order, s['favorite']),
            'counter': s['counter']}


def plan_live(state, blueprint, replace=None, expect=None, taken=()):
    """What to write into the running game's history for `blueprint` (see the module). expect: the sha256 the entry to
    replace must still have (the page showed it). taken: picture numbers the saves use or cached pictures have."""
    s = read_state(state)
    order = T.places(s['order'])
    index, replacing, newest = T.choose_entry(order, s['favorite'], replace)
    if expect is not None and hashlib.sha256(s['blobs'][index]).hexdigest() != expect:
        raise Changed(f'the game has another blueprint at entry {index} now: choose where to import again')
    new_order = T.order_after(order, index, newest)
    if sorted(v for v in new_order if v >= 0) != list(range(sum(v >= 0 for v in new_order))):
        raise T.BlueprintError('the history\'s order is not 0, 1, 2 ... after the import')
    position, target = T.camera_from(blueprint, order, s['camera_pos'], s['camera_at'], s['blobs'])
    replaced = ({'index': index, 'order': order[index], 'favorite': s['favorite'][index], 'picture': s['picture'][index],
                 **summary_of(s['blobs'][index])} if replacing else None)
    return {'index': index, 'place': new_order[index] + 1, 'replaced': replaced, 'order': new_order,
            'camera_pos': list(position), 'camera_at': list(target),
            'picture': T.next_picture(s['counter'], set(taken) | {p for p in s['picture'] if p >= 0}),
            'counter': s['counter'] + 1, 'cai': base64.b64encode(blueprint.blob).decode('ascii'),
            'blueprint': blueprint.summary()}
