#!/usr/bin/env python3
"""Inspect an Odyssey XCI/NSP without extracting game content or printing keys."""

import argparse
import sys
from collections import Counter
from pathlib import Path

BASE_TITLE = "0100000000010000"
UPDATE_TITLE = "0100000000010800"


def inspect(game: Path, keys_path: Path) -> int:
    if not game.is_file():
        print("Game file was not found.", file=sys.stderr)
        return 2
    if not keys_path.is_file():
        print("Key file was not found.", file=sys.stderr)
        return 2

    scripts = Path(__file__).resolve().parents[1] / "third_party" / "totk-scripts"
    sys.path.insert(0, str(scripts))
    try:
        from extract_exefs import container_entries, load_keys, nca_inventory
    except ImportError as error:
        print(f"Missing parser dependency: {error.name}. Install it in this Python environment.", file=sys.stderr)
        return 2

    try:
        keys = load_keys(keys_path)
        with game.open("rb") as source:
            kind, entries = container_entries(source, game.stat().st_size)
            records = nca_inventory(source, entries, keys)
    except (OSError, ValueError) as error:
        print(f"Could not inspect container: {error}", file=sys.stderr)
        return 2

    ids = Counter(record["title_id"] for record, _ in records)
    print(f"Container: {kind.upper()}")
    print(f"NCA files: {len(records)}")
    for title_id, count in sorted(ids.items()):
        label = " (Odyssey base)" if title_id == BASE_TITLE else " (Odyssey update)" if title_id == UPDATE_TITLE else ""
        print(f"Title ID: {title_id}{label}; NCA count: {count}")
    if BASE_TITLE not in ids and UPDATE_TITLE not in ids:
        print("This container does not contain the expected Odyssey title ID.", file=sys.stderr)
        return 1
    message = update_missing(entries, records)
    if message:
        print(message, file=sys.stderr)
        return 1
    return 0


def is_update_program(record, header) -> bool:
    """The update's Program NCA, as scripts/extract_code.py takes it: the base title ID, with a BKTR (patch) section."""
    return record["content_type"] == 0 and record["title_id"] == BASE_TITLE and \
        any(header[0x400 + i * 512 + 4] == 4 for i in range(4))


def update_missing(entries, records):
    """Why this file cannot be built (the game is built from update 1.3.0's or 1.4.1's code), or None. Reports 764 and
    757-763 (2026-12-18): the base game alone, or a compressed update joined as it was, went on to step 2 and stopped on
    "Expected exactly one Odyssey update Program NCA", which said nothing of the update."""
    if any(is_update_program(record, header) for record, header in records):
        return None
    if any(name.lower().endswith(".ncz") for name, _, _ in entries):
        return ("cannot build: the update in this file is compressed (NSZ). MNG Launcher 1.2.7 and later open it "
                "themselves; on the command line, decompress it to an NSP first.")
    return ("cannot build: this file holds the base game without update 1.3.0 or 1.4.1, and Odyssey is built from the "
            "update's code. Add the update file (NSP or NSZ): in MNG Launcher drop it together with the base game; on "
            "the command line pass it with --update.")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path, help="Odyssey XCI or NSP file")
    parser.add_argument("--keys", type=Path, required=True, help="prod.keys from your own Switch")
    args = parser.parse_args()
    return inspect(args.game, args.keys)


if __name__ == "__main__":
    raise SystemExit(main())
