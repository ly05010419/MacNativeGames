"""DAVE imports the repository's shared offline-rewriter helpers."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4]))
from shared.third_party.d2r.nsoimg import direct_target, exclusive_groups, load, header, mod0, func_starts, relocs  # noqa: E402,F401
