"""Regenerate only DAVE's local texture shader header."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[6]))
from shared.third_party.d2r_gfx.gfx.tex.gen_bctc_msl import generate

if __name__ == '__main__':
    generate(Path(__file__).resolve().parent)
