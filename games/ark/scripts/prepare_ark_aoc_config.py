#!/usr/bin/env python3
"""Write build/game-data/<version>/aoc-config.txt for ARK's DMROMFS1 add-on content images.

The runtime (runtime/ark_aoc.c) reads AOC<n>_IMAGE_SIZE / AOC<n>_IMAGE_SHA256 and verifies each
extracted/v<ver>/aoc/<n>.img against them at start (with the same proof record as romfs.c).
"""
import argparse
import hashlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--version", default="v1114112")
    p.add_argument("--aoc", type=Path, default=None)
    p.add_argument("--out", type=Path, default=None)
    a = p.parse_args()
    aoc = a.aoc or ROOT / f"extracted/{a.version}/aoc"
    out = a.out or ROOT / f"build/game-data/{a.version}/aoc-config.txt"
    imgs = sorted((x for x in aoc.glob("*.img")), key=lambda x: int(x.stem))
    lines = []
    mask = 0
    for img in imgs:
        h = hashlib.sha256()
        with img.open("rb") as f:
            for chunk in iter(lambda: f.read(8 << 20), b""):
                h.update(chunk)
        idx = int(img.stem)
        mask |= 1 << (idx - 1)
        lines.append(f"AOC{idx}_IMAGE_SIZE {img.stat().st_size}\nAOC{idx}_IMAGE_SHA256 {h.hexdigest()}\n")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(f"AOC_PRESENT_MASK {mask}\n" + "".join(lines))
    print(f"aoc-config: {len(imgs)} packs -> {out}")


if __name__ == "__main__":
    main()
