"""Execute the Havok deactivation pacing veneers and logic on the native CPU."""
import json
from pathlib import Path
import platform
import subprocess
import sys
import unittest


@unittest.skipUnless(platform.system() == 'Darwin' and platform.machine() == 'arm64', 'native Apple silicon probe')
class HavokDeactivationPacing(unittest.TestCase):
    def test_console_pace_scaling_and_register_preservation(self):
        script = Path(__file__).resolve().parents[1] / 'games/botw/scripts/verify_phys_tick_patch.py'
        result = subprocess.run([sys.executable, str(script)], check=True, capture_output=True, text=True)
        report = json.loads(result.stdout)
        self.assertEqual(report['status'], 'pass')
        self.assertGreater(report['reg_checks'], 800)
        self.assertGreater(report['body_checks'], 800)
        self.assertEqual(report['unpatched_frozen_rates'], 3)


if __name__ == '__main__':
    unittest.main()
