"""CI groups preserve every discovered case and still report import failures."""
import importlib.util
from pathlib import Path
import unittest

SPEC = importlib.util.spec_from_file_location('run_source_tests', Path(__file__).resolve().parents[1]/'.github/run_source_tests.py')
CI = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CI)


def cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from cases(test)
        else:
            yield test


def case(module):
    return type('Probe', (unittest.TestCase,), {'__module__': module, 'runTest': lambda self: None})()


class CIGroups(unittest.TestCase):
    def groups(self, suite):
        """Every group of the root suite (not the games' own tests) -> its cases."""
        return {group: list(cases(CI.select(suite, group))) for group in CI.GROUPS if group != 'games'}

    def test_groups_cover_nested_suites_exactly_once_in_order(self):
        tests = [case(name) for name in ('test_one', 'test_settings_panel', 'test_two', 'test_settings_panel', 'test_three', 'test_four')]
        suite = unittest.TestSuite([unittest.TestSuite(tests[:2]), unittest.TestSuite(tests[2:])])
        groups = self.groups(suite)
        self.assertEqual(groups['settings'], [tests[1], tests[3]])
        for found in groups.values():
            self.assertEqual(found, [test for test in tests if test in found])   # in their order
        self.assertEqual(sorted(map(id, sum(groups.values(), []))), sorted(map(id, tests)))
        self.assertEqual(list(cases(suite)), tests)

    def test_a_failed_import_is_kept_in_one_core_group(self):
        suite = unittest.TestLoader().loadTestsFromName('_mng_missing_test_module_')
        groups = self.groups(suite)
        self.assertEqual(groups['settings'], [])
        self.assertEqual(sum(groups.values(), []), list(cases(suite)))

    def test_the_core_groups_share_the_files(self):
        """One job with all of them was cut off at its time limit after its last test had passed (2026-12-15)."""
        names = [path.stem for path in Path(__file__).parent.glob('test_*.py') if path.stem != 'test_settings_panel']
        for group in CI.CORE_GROUPS:
            share = sum(CI.group_of(name) == group for name in names) / len(names)
            self.assertLess(share, 1.25 / len(CI.CORE_GROUPS), group)

    def test_the_workflow_runs_every_group(self):
        """games/oot/tests had three failures on main for three weeks because nothing ran it (32fd23c9)."""
        root = Path(__file__).resolve().parents[1]
        workflow = (root / '.github/workflows/tests.yml').read_text()
        self.assertIn(f'group: [{", ".join(CI.GROUPS)}]', workflow)
        self.assertIn('oot', CI.GAME_TESTS)
        for game in CI.GAME_TESTS:
            self.assertTrue(list((root / 'games' / game / 'tests').glob('test_*.py')), game)

    def test_settings_helpers_in_other_modules_stay_in_core(self):
        self.assertIn(CI.group_of('test_frame_lock'), CI.CORE_GROUPS)


if __name__ == '__main__':
    unittest.main()
