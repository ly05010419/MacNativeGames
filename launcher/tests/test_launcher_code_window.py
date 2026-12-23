"""The window's side of code updates (user 2026-12-22: "用户极速更新就能下载代码用"): it reads what the real bundled_job.py
prints and writes (CodeNews.swift and Reports.swift, built alone), and it never starts a job while the Launcher itself is
being replaced, or replaces the Launcher under a job."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

from _repos import MAC
import _code_updates as made
from _code_updates import write
from test_launcher_code_updates import COMMITS, LauncherCase, code

SWIFT = MAC / 'Sources/MNGBuilder'
# One line for each line of a job as the window reads it, then what code-check.json says for the Launcher argv[1] names
MAIN = '''
import Foundation
setvbuf(stdout, nil, _IOLBF, 0)
while let line = readLine() {
    guard let data = line.data(using: .utf8) else { continue }
    if let e = try? JSONDecoder().decode(BuildEvent.self, from: data) {
        if e.event == "code" {
            if let step = CodeNews.Step(state: e.state, done: e.done, total: e.total) {
                print("step", step.state, step.part.map { String(format: "%.2f", $0) } ?? "-", e.elapsed ?? -1)
            } else { print("at work", e.number ?? -1) }
        } else { print(e.event, e.ok ?? "-", e.new ?? "-", e.number ?? "-", e.cancelled ?? "-", e.message ?? "-") }
    } else if line.hasPrefix("{\\"code\\""), let n = try? JSONDecoder().decode(CodeNews.Numbers.self, from: data) {
        print("numbers", n.code ?? -1, n.here ?? -1, n.newer)
    }
}
if let news = CodeNews.read(try? Data(contentsOf: URL(fileURLWithPath: CommandLine.arguments[2])), carried: CommandLine.arguments[1]) {
    let day = DateFormatter(); day.dateFormat = "yyyy-MM-dd"; day.timeZone = TimeZone(identifier: "Europe/Berlin")
    print("known", news.code ?? -1)
    for u in news.updates { print("update", u.number, u.day.map(day.string) ?? "-", u.items.map(\\.zh).joined(separator: "|")) }
} else { print("nothing") }
print(CodeNews.isPackage(URL(fileURLWithPath: "/a/MNG-Code-5731 (1).MNGCODE")), CodeNews.isPackage(URL(fileURLWithPath: "/a/game.nsp")))
'''


class TheWindowReads(LauncherCase):
    @classmethod
    def setUpClass(cls):
        swiftc = shutil.which('swiftc')
        if not swiftc:
            raise unittest.SkipTest('no swiftc on this Mac')
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        main = Path(folder.name) / 'main.swift'
        main.write_text(MAIN)
        cls.reader = str(Path(folder.name) / 'read')
        built = subprocess.run([swiftc, '-swift-version', '5', '-o', cls.reader, str(SWIFT / 'CodeNews.swift'), str(SWIFT / 'Reports.swift'),
                                str(main)], capture_output=True, text=True)
        if built.returncode:
            raise AssertionError(built.stderr)

    def window(self, output, digest=None):
        """(a line for each line of the job, what code-check.json says)."""
        done = subprocess.run([self.reader, digest or self.digest, str(self.sources / 'code-check.json')], input=output,
                              capture_output=True, text=True, check=True)
        *lines, package = done.stdout.splitlines()
        self.assertEqual(package, 'true false')   # what is a code update's file, by its name alone
        at = next(i for i, line in enumerate(lines) if line.startswith(('known', 'nothing')))
        return lines[:at], lines[at:]

    def test_a_build_that_gets_the_newest_code(self):
        self.publish(2, write(self.two, {'games/oot/table.bin': os.urandom(1_500_000)}))
        self.server.slow = 0.05   # so there is something of it to see on the way
        _, _, out = self.build()
        lines, _ = self.window(out)
        self.assertRegex(lines[0], r'^step looking - 0\.0$')
        parts = [float(line.split()[2]) for line in lines if line.startswith('step downloading')]
        self.assertTrue(parts == sorted(parts) and 0 < parts[0] < 1 and parts[-1] == 1, lines)
        self.assertRegex(lines[-2], r'^step installing - \d')
        self.assertEqual(lines[-1], 'at work 2')

    def test_a_code_update_dropped_on_it(self):
        package, _ = self.publish(2, self.two)
        for new in ('true', 'false'):
            lines, _ = self.window(self.job('code', package)[2])
            self.assertEqual(lines[-1], f'done true {new} 2 - -')
        lines, _ = self.window(self.job('code', self.root / 'gone.mngcode', ok=1)[2])
        self.assertEqual(lines[-1], 'done false - - - gone.mngcode cannot be read (No such file or directory).')

    def test_what_is_out(self):
        self.assertEqual(self.window('')[1], ['nothing'])
        notes = [made.note(number, zh=f'第 {number} 份', time=f'2026-12-2{number}T23:30:00+01:00') for number in (1, 2, 3)]
        self.publish(3, code(self.root / 'three', 3, {'build_app.py': 'print("three")\n'}, self.two), notes=notes)
        lines, known = self.window(self.job('news')[2])
        self.assertEqual(lines, ['numbers 3 1 true'])
        # the notes of what came after the code this Launcher carries, the newest first; not another Launcher's
        self.assertEqual(known, ['known 3', 'update 3 2026-12-23 第 3 份', 'update 2 2026-12-22 第 2 份'])
        self.assertEqual(self.window('', digest='e' * 64)[1], ['nothing'])
        self.assertEqual(self.build()[0]['ran'], COMMITS[3])
        self.assertEqual(self.window(self.job('news')[2])[0], ['numbers 3 3 false'])


class TheWindow(unittest.TestCase):
    def source(self, name):
        return (SWIFT / f'{name}.swift').read_text()

    def test_no_job_starts_while_the_launcher_is_replaced_nor_the_other_way_round(self):
        model = self.source('Model')
        self.assertIn('var busy: Bool { jobRunning || launcherUpdateRunning }', model)
        starts = re.findall(r'\n    func (\w+)\([^)]*\) \{\n(?:(?!\n    \}).)*?\n        start\(BuildRequest', model, re.S)
        self.assertEqual(sorted(starts), ['build', 'install', 'quickStart', 'update', 'updateShaders'])   # every way to a job
        for name in starts:
            body = re.search(rf'\n    func {name}\([^)]*\) \{{\n(?:(?!\n    \}}).)*?start\(BuildRequest', model, re.S).group(0)
            self.assertTrue('guard !busy' in body or (name == 'build' and 'canBuild else' in body), name)
        self.assertIn('var canBuild: Bool { !busy && ', model)
        self.assertIn('var launcherUpdateBlocked: Bool { jobRunning || codeJob != nil }', self.source('LauncherUpdate'))
        takes = re.search(r'\n    func getCode\(.*?\n    \}', self.source('CodeUpdate'), re.S).group(0)
        self.assertLess(takes.index('guard !launcherUpdateRunning else {'), takes.index('try Job('))

    def test_each_job_starts_its_own_clock(self):
        """The time getting the code took is added to the job's own; the next job here or one followed from elsewhere has none."""
        model = self.source('Model')
        for name in ('start', 'lookForExternal'):
            body = re.search(rf'\n    (?:private )?func {name}\([^)]*\) \{{\n.*?\n    \}}', model, re.S).group(0)
            self.assertIn('codeStep = nil; codeSeconds = 0', body, name)

    def test_a_code_update_is_never_taken_for_a_games_file(self):
        model = self.source('Model')
        for name in ('open', 'add', 'replace', 'setKeys'):   # every way files come in
            body = re.search(rf'\n    func {name}\(.*?\n    \}}', model, re.S).group(0)
            self.assertIn('withoutCode(', body, name)
        self.assertIn('.onDrop(of: [.fileURL], delegate: CodeFileDrop { model.getCode($0) })', self.source('App'))

    def test_the_build_page_reads_the_files_with_the_newest_code(self):
        """A first build has no installed game to update: without this the older code would refuse files only the newest
        code builds, and nothing would ever get that code."""
        opens = re.search(r'\n    func openBuild\(\) \{.*?\n    \}', self.source('Model'), re.S).group(0)
        self.assertIn('getNewestCode()', opens)
        update = self.source('CodeUpdate')
        self.assertIn('if codeNumbers.newer, !busy, codeJob == nil { getCode(nil) }', update)
        self.assertIn('if e.new == true { Task { await runChecks(); await loadInstalled(); await classify() } }', update)

    def test_it_asks_what_is_out_at_the_start_and_every_ten_minutes(self):
        update = self.source('CodeUpdate')
        self.assertIn('static let every: TimeInterval = 600', update)
        self.assertIn('Timer.scheduledTimer(withTimeInterval: CodeUpdate.every, repeats: true)', update)
        self.assertIn('startLookingForNews()', self.source('Model'))

    def test_both_languages_say_what_is_going_on(self):
        strings = self.source('Strings')
        for word in ('正在下载最新代码', '正在查找最新代码…', '正在装最新代码…', 'Downloading the newest code', 'Looking for the newest code…'):
            self.assertIn(word, strings)
        self.assertIn('CodeStepLine(step: step)', self.source('ActionSection'))
        self.assertIn('ForEach(code, id: \\.number)', self.source('WhatsNew'))


if __name__ == '__main__':
    unittest.main()
