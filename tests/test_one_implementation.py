"""One implementation only (user 2026-12-07: "我说了 不维护 两套实现！", "加上测试 以后不准维护 两个实现").

The project's implementation is ours: the runtime of games/totk's line, the d2r_gfx graphics layer and the totk_xlate
translator. nxnative's own runtime (its dm/host as runtime/host, dm/gfx, the dmsh_xlate translator), copied in as a
game's base, is a second implementation that every fix and optimisation would have to be made twice in. This fails when
a game folder carries it, so a pull request that adds one turns red on CI.

Why it exists: PR #2477 (Hyrule Warriors: Definitive Edition, copied nxnative -> games/jamboree -> games/aoc) was reviewed
as "prebuilt tools without source" and merged into a local main before anyone said it was nxnative's implementation; it
was withdrawn the same day.

EXISTING are the games already in main on nxnative's runtime when this test was written. What happens to them is the
owner's decision; until then the list may only shrink (a game that no longer carries the runtime must leave it), and no
game may join it.
"""
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]

# Already in main on 2026-12-07, none of them in MNG Launcher's games. Never add to this list.
EXISTING = {
    'aoc': 'Hyrule Warriors: Age of Calamity (2026-10-27)',
    'jamboree': 'Super Mario Party Jamboree (2026-10-25)',
    'la': "The Legend of Zelda: Link's Awakening (2026-11-08)",
    'mk8d': 'Mario Kart 8 Deluxe (2026-10-28)',
    'worldend': 'Worldend Syndrome (2026-11-14)',
    'ss': 'The Legend of Zelda: Skyward Sword HD (2026-11-11)',
    # our runtime (a fork of games/wonder's), but its Switch 2 shaders go through nxnative's dmsh_xlate source
    # (third_party/nxnative, PR #983's commit, built by tools/ampere_service): a second translator
    'mkw': 'Mario Kart World (2026-11-03), the shader translator only',
}

def nxnative_markers(game):
    """What in this game folder is nxnative's runtime; empty when there is none. It looks at what the game is built
    from, not at what its notes mention: games/tmnt and games/xc3 borrow single files from games on nxnative (a movie
    decoder, stb_vorbis) and run on our runtime, and their third_party records say so."""
    found = []
    if (game / 'runtime' / 'host').is_dir():
        found.append('runtime/host (nxnative dm/host)')
    for path in game.rglob('*'):
        rel = path.relative_to(game).as_posix()
        if path.name.startswith('dmsh_xlate'):
            found.append(f'{rel} (nxnative dmsh_xlate translator)')
        elif path.is_dir() and (rel.endswith('dm/host') or rel.endswith('dm/gfx')):
            found.append(f'{rel} (nxnative source tree)')
    return sorted(set(found))


def games_on_nxnative(root):
    games = root / 'games'
    return {g.name: m for g in sorted(games.iterdir()) if g.is_dir() for m in [nxnative_markers(g)] if m}


class OneImplementation(unittest.TestCase):
    def test_no_new_game_on_nxnatives_runtime(self):
        new = {name: marks for name, marks in games_on_nxnative(REPO).items() if name not in EXISTING}
        self.assertEqual(new, {}, 'a game carries nxnative\'s runtime, a second implementation the project does not '
                                  'keep (user 2026-12-07 "以后不准维护 两个实现"): port it onto ours (games/totk\'s '
                                  'runtime, d2r_gfx, totk_xlate) instead. Do not add it to EXISTING.')

    def test_existing_list_only_shrinks(self):
        found = games_on_nxnative(REPO)
        stale = sorted(name for name in EXISTING if name not in found)
        self.assertEqual(stale, [], 'these no longer carry nxnative\'s runtime (or are gone): remove them from EXISTING')

    def test_each_marker_is_caught_and_ours_is_not(self):
        with tempfile.TemporaryDirectory() as tmp:
            games = Path(tmp) / 'games'
            (games / 'host' / 'runtime' / 'host').mkdir(parents=True)
            (games / 'xlate' / 'prebuilt' / 'macos-arm64').mkdir(parents=True)
            (games / 'xlate' / 'prebuilt' / 'macos-arm64' / 'dmsh_xlate').write_bytes(b'')
            (games / 'tree' / 'src' / 'dm' / 'gfx').mkdir(parents=True)
            # ours: d2r_gfx whose comments mention nxnative, a runtime/gfx folder, a record of one borrowed file
            (games / 'ours' / 'third_party' / 'd2r_gfx' / 'gfx' / 'nvn').mkdir(parents=True)
            (games / 'ours' / 'third_party' / 'd2r_gfx' / 'gfx' / 'nvn' / 'nvn_obj.h').write_text(
                '/* like seedds/nxnative dm/gfx */')
            (games / 'ours' / 'runtime' / 'gfx').mkdir(parents=True)
            (games / 'ours' / 'third_party' / 'COPIES.md').write_text('hle_movie.c from games/jamboree/runtime/host')
            self.assertEqual(sorted(games_on_nxnative(Path(tmp))), ['host', 'tree', 'xlate'])


if __name__ == '__main__':
    unittest.main()
