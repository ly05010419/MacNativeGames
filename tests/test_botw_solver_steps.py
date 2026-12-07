"""Execute the Havok solver microsteps veneer on the native CPU."""
import json
from pathlib import Path
import platform
import subprocess
import sys
import unittest


@unittest.skipUnless(platform.system() == 'Darwin' and platform.machine() == 'arm64', 'native Apple silicon probe')
class HavokSolverMicrosteps(unittest.TestCase):
    def test_curve_and_dt_register_preservation(self):
        script = Path(__file__).resolve().parents[1] / 'games/botw/scripts/verify_solver_steps_patch.py'
        result = subprocess.run([sys.executable, str(script)], check=True, capture_output=True, text=True)
        report = json.loads(result.stdout)
        self.assertEqual(report['status'], 'pass')
        self.assertGreaterEqual(report['checks'], 14)


if __name__ == '__main__':
    unittest.main()
