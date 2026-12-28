"""Why hactool could not merge a game with its update, in its own words. The six scripts that merge an update's RomFS
(totk, botw, acnh, lm3, ori, xcx) said only "BKTR verification failed": the 19 reports of it on the site up to
2026-12-25 did not tell which of the two files was at fault, since hactool's output stays on the player's Mac."""
import re

BAD = re.compile(r'\(FAIL\)|\(INVALID\)|Failed to|Error:')
UNSIGNED = re.compile(r'\s*(?:Fixed-Key Signature|NPDM Signature) \(FAIL\)')   # needs Nintendo's public keys: never a data failure
LONG_HEX = re.compile(r'[0-9A-Fa-f]{32,}')
LINES = 6


def why(log, code):
    """The message of a merge that did not verify. log: hactool's output; code: its exit code. No long hex: hactool
    repeats a key it cannot read."""
    lines = [' '.join(line.split()) for line in log.splitlines() if line.strip()]
    found = [line for line in lines if BAD.search(line) and not UNSIGNED.match(line)] or (lines[-2:] if code else [])
    found = [LONG_HEX.sub('<hex removed>', line)[:160] for line in dict.fromkeys(found)][:LINES]
    said = '; '.join(found) or 'no output'
    return (f'BKTR verification failed (hactool exit {code}: {said}). The base game file or the update file is damaged or '
            'incomplete, or the update is not one of this base game: dump both again. '
            '（本体或更新文件损坏、不完整，或两个不配套：请重新导出这两个文件。）')
