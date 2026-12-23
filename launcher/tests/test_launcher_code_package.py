"""The file a code update is (launcher/code_package.py; user 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能下载代码用"): it turns the
code a Launcher carries into the new code exactly, is small, and is refused when damaged or not signed as it must be."""
import json
import os
from pathlib import Path
import random
import shutil
import stat
import subprocess
import tempfile
import unittest
import zipfile

import _code_updates as made
from _code_updates import write
from tools.builder_app import code_package


def noise(seed, size):
    return random.Random(seed).randbytes(size)


FIRST, SECOND = code_package.SIBLING, code_package.SIBLING_FOLDER + 'another-runtime'
OLD = {
    'build_app.py': 'print("old")\n',
    'same.txt': 'the same\n',
    'gone.txt': 'taken away\n',
    'deep/er/gone.txt': 'the last file of its folder\n',
    'run.sh': 'echo a script\n',
    'games/a/runtime/moved.h': 'x' * 5000 + 'moved as it is\n',
    'games/a/runtime/big.bin': noise(1, 3 << 20),
    'games/a/link.h': ('->', 'runtime/moved.h'),
    'games/a/other_link.h': ('->', 'runtime/big.bin'),
    'games/a/was_a_link': ('->', '../../same.txt'),
    'games/a/was_a_file': 'a file\n',
    'games/a/was_a_folder/inside.txt': 'inside\n',
    'games/a/was_a_file_now_a_folder': 'a file\n',
    FIRST: ('x', noise(2, 2 << 20)),
    SECOND: ('x', noise(3, 2 << 20)),
}


def new_code(root):
    """The new code: every way a file can change."""
    big = bytearray(noise(1, 3 << 20))
    big[1000:1010] = b'0123456789'
    write(root, {
        'build_app.py': 'print("new")\n', 'gone.txt': None, 'deep/er/gone.txt': None,
        'games/a/runtime/moved.h': None, 'shared/runtime/moved.h': OLD['games/a/runtime/moved.h'],
        'games/a/runtime/big.bin': bytes(big),
        'games/a/link.h': ('->', '../../shared/runtime/moved.h'), 'games/a/other_link.h': None,
        'games/a/was_a_link': 'a file now\n', 'games/a/was_a_file': ('->', '../../same.txt'),
        'games/a/was_a_folder/inside.txt': None, 'games/a/was_a_file_now_a_folder': None,
        'empty': '', '游戏/说明.txt': '中文\n', 'games/b/new/file.c': 'int main(void) { return 0; }\n' * 50,
        FIRST: ('x', noise(2, 2 << 20) + b'more'), SECOND: ('x', noise(3, 2 << 20) + b'more'),
    })
    (root / 'games/a/was_a_folder').rmdir()
    write(root, {'games/a/was_a_folder': 'a file now\n', 'games/a/was_a_file_now_a_folder/inside.txt': 'inside\n'})
    (root / 'deep/er').rmdir()
    (root / 'deep').rmdir()
    (root / 'run.sh').chmod(0o755)
    return root


class Folder(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.old = write(self.root / 'old', OLD)
        self.new = new_code(write(self.root / 'new', OLD))

    def part(self, old=None, new=None):
        path = self.root / 'a.part'
        with path.open('wb') as out:
            digest = code_package.write_part(old or self.old, new or self.new, out)
        return path, digest

    def applied(self, path, offset=0, size=None, old=None):
        """The carried code after the part; a copy of it, and a folder for the new files, each time."""
        work = Path(tempfile.mkdtemp(dir=self.root))
        shutil.copytree(old or self.old, work / 'code', symlinks=True)
        (work / 'made').mkdir()
        code_package.apply(path, offset, path.stat().st_size if size is None else size, work / 'code', work / 'made')
        self.assertEqual([p for p in (work / 'made').rglob('*') if p.is_file()], [])   # every file moved into the code
        return work / 'code'


class Part(Folder):
    def test_the_carried_code_becomes_the_new_code_exactly(self):
        path, digest = self.part()
        result = self.applied(path)
        self.assertEqual(code_package.tree(result), code_package.tree(self.new))
        self.assertEqual(code_package.digest(code_package.tree(result)), digest)
        self.assertFalse((result / 'deep').exists())   # no empty folder is left, as git leaves none
        self.assertEqual((result / 'games/a/link.h').read_bytes(), (result / 'shared/runtime/moved.h').read_bytes())
        self.assertTrue(os.access(result / 'run.sh', os.X_OK))
        self.assertEqual((result / '游戏/说明.txt').read_text(), '中文\n')

    def test_it_holds_what_changed_and_not_what_moved(self):
        """7 MB of noise in the code, which no compression makes smaller: only the changes are in the part."""
        path, _ = self.part()
        self.assertLess(path.stat().st_size, 4000)

    def test_nothing_changed_is_nothing_to_send(self):
        path, digest = self.part(new=self.old)
        self.assertLess(path.stat().st_size, 200)
        self.assertEqual(code_package.digest(code_package.tree(self.applied(path))), digest)

    def test_from_other_old_code_another_digest_or_a_refusal(self):
        """The caller compares the digest: a part for another Launcher's code never passes for the new code."""
        path, digest = self.part()
        other = write(self.root / 'other', {**OLD, 'games/a/runtime/big.bin': noise(9, 3 << 20)})
        try:
            self.assertNotEqual(code_package.digest(code_package.tree(self.applied(path, old=other))), digest)
        except code_package.PackageError:
            pass

    def test_a_damaged_part_is_refused_or_gives_another_digest(self):
        """The part's SHA-256 is checked before it is used; this is what stands behind that. Damage ends in PackageError, in a
        file that is not there (code_updates.py takes both for a failed update) or in a digest that tells; a bit of a
        frame's header may change nothing at all."""
        path, digest = self.part()
        good, harmless = path.read_bytes(), []
        places = list(range(0, 40)) + list(range(40, len(good), max(1, len(good) // 40)))
        for at in places:
            bad = bytearray(good)
            bad[at] ^= 0x41
            path.write_bytes(bad)
            try:
                result = code_package.digest(code_package.tree(self.applied(path)))
            except (code_package.PackageError, OSError):
                continue
            if result == digest:
                harmless.append(at)
        self.assertLess(len(harmless), 5, harmless)
        for size in (0, 3, 4, 50, len(good) - 1):
            path.write_bytes(good[:size])
            with self.assertRaises(code_package.PackageError, msg=size):
                self.applied(path)
        path.write_bytes(good + b'x')
        with self.assertRaises(code_package.PackageError):
            self.applied(path)

    def test_no_path_leaves_the_code(self):
        for path in ('', '/etc/passwd', '../x', 'a/../../x', 'a//b', './a', 'a/.', 'a\0b'):
            with self.assertRaises(code_package.PackageError, msg=path):
                code_package._inside(self.root, path)

    def test_the_digest_sees_every_change(self):
        first = code_package.digest(code_package.tree(self.old))
        changes = {'a content': lambda r: write(r, {'same.txt': 'not the same\n'}),
                   'a name': lambda r: (r / 'same.txt').rename(r / 'sane.txt'),
                   'a program': lambda r: (r / 'same.txt').chmod(0o755), 'one more': lambda r: write(r, {'more': ''}),
                   'one less': lambda r: (r / 'same.txt').unlink(),
                   'a link': lambda r: write(r, {'games/a/link.h': ('->', 'elsewhere')}),
                   'a file for a link': lambda r: write(r, {'games/a/link.h': 'runtime/moved.h'})}
        for name, change in changes.items():
            copy = Path(tempfile.mkdtemp(dir=self.root)) / 'copy'
            shutil.copytree(self.old, copy, symlinks=True)
            self.assertEqual(code_package.digest(code_package.tree(copy)), first)
            change(copy)
            self.assertNotEqual(code_package.digest(code_package.tree(copy)), first, name)


class Package(Folder):
    def setUp(self):
        super().setUp()
        self.older = write(self.root / 'older', {'build_app.py': 'print("older")\n', 'same.txt': 'the same\n'})
        self.package, self.statement = made.package(
            self.root / 'out', {'1.3.1': (self.old, 'a' * 64), '1.4.0': (self.older, 'b' * 64)}, self.new, number=7)

    def read(self, file, requirement=made.ANYONE):
        return code_package.read_statement(file, requirement, tempfile.mkdtemp(dir=self.root))

    def test_each_launcher_finds_its_part_in_the_package(self):
        said = self.read(self.package)
        self.assertEqual(said, self.statement)
        self.assertEqual((said['number'], said['package']), (7, 'MNG-Code-7.mngcode'))
        for archive, old in (('a' * 64, self.old), ('b' * 64, self.older)):
            part = said['carried'][archive]
            code = self.applied(self.package, part['offset'], part['size'], old)
            self.assertEqual(code_package.digest(code_package.tree(code)), part['tree'])
            self.assertEqual(code_package.tree(code), code_package.tree(self.new))

    def test_a_step_from_an_earlier_update(self):
        """The same new code from the folder of an update that is already there: smaller, and named by where it starts."""
        between = new_code(write(self.root / 'between', OLD))
        write(between, {'build_app.py': 'print("between")\n'})
        package, said = made.package(self.root / 'steps', {'1.3.1': (self.old, 'a' * 64)}, self.new, steps=[between])
        self.assertEqual(self.read(package), said)
        (step,), own = said['steps'], said['carried']['a' * 64]
        self.assertEqual(step['from'], code_package.digest(code_package.tree(between)))
        self.assertEqual(step['tree'], own['tree'])
        self.assertLess(step['size'], own['size'])
        code = self.applied(package, step['offset'], step['size'], between)
        self.assertEqual(code_package.digest(code_package.tree(code)), step['tree'])

    def test_the_statement_alone_says_the_same(self):
        alone = self.package.with_name(code_package.STATEMENT_FILE)
        self.assertEqual(self.read(alone), self.statement)
        self.assertLess(alone.stat().st_size, 20000)

    def test_only_our_signature_is_taken(self):
        for requirement in ('identifier "org.macnativegames.builder"',
                            f'{made.ANYONE} and anchor apple generic and certificate leaf[subject.OU] = "ABCDE12345"'):
            with self.assertRaisesRegex(code_package.PackageError, 'signature'):
                self.read(self.package, requirement)
        for name, sign in (('another name', lambda b: made.sign(b, 'org.example.code')), ('none', lambda b: None)):
            package, _ = made.package(self.root / name, {'1.3.1': (self.old, 'a' * 64)}, self.new, sign=sign)
            with self.assertRaisesRegex(code_package.PackageError, 'signature', msg=name):
                self.read(package)

    def bundle(self, change):
        """code.zip with its bundle changed after it was signed."""
        folder = Path(tempfile.mkdtemp(dir=self.root))
        with zipfile.ZipFile(self.package.with_name(code_package.STATEMENT_FILE)) as z:
            z.extractall(folder)
        change(folder / code_package.BUNDLE)
        out = folder / 'changed.zip'
        with zipfile.ZipFile(out, 'w') as z:
            for path in sorted((folder / code_package.BUNDLE).rglob('*')):
                if path.is_file():
                    z.write(path, path.relative_to(folder).as_posix())
        return out

    def test_a_statement_changed_after_it_was_signed_is_refused(self):
        def other_code(bundle):
            path = bundle / code_package.STATEMENT
            path.write_text(path.read_text().replace('c' * 40, 'd' * 40))
        self.assertEqual(self.read(self.bundle(lambda b: None)), self.statement)
        for change in (other_code, lambda b: (b / 'Contents/Resources/more.txt').write_text('x'),
                       lambda b: (b / 'Contents/_CodeSignature/CodeResources').unlink()):
            with self.assertRaisesRegex(code_package.PackageError, 'signature'):
                self.read(self.bundle(change))

    def test_what_is_no_code_update_is_refused(self):
        folder = Path(tempfile.mkdtemp(dir=self.root))
        (folder / 'words.mngcode').write_text('not a ZIP')
        with zipfile.ZipFile(folder / 'empty.mngcode', 'w') as z:
            z.writestr('hello.txt', 'hello')
        with zipfile.ZipFile(folder / 'outside.mngcode', 'w') as z:
            z.writestr(code_package.BUNDLE + '/../../outside.txt', 'x')
        with zipfile.ZipFile(folder / 'link.mngcode', 'w') as z:
            link = zipfile.ZipInfo(code_package.BUNDLE + '/Contents/Resources')
            link.external_attr = (stat.S_IFLNK | 0o777) << 16
            z.writestr(link, '/tmp')
        with zipfile.ZipFile(folder / 'large.mngcode', 'w', zipfile.ZIP_DEFLATED) as z:
            z.writestr(code_package.BUNDLE + '/Contents/Resources/code.json', b'0' * (code_package.MAX_BUNDLE + 1))
        for name in ('words', 'empty', 'outside', 'link', 'large'):
            with self.assertRaises(code_package.PackageError, msg=name):
                self.read(folder / f'{name}.mngcode')
        self.assertFalse((self.root / 'outside.txt').exists())
        self.assertFalse((folder / 'outside.txt').exists())

    def test_a_later_format_asks_for_a_newer_launcher(self):
        with self.assertRaises(code_package.NewerFormat):
            code_package.check({'format': code_package.FORMAT + 1, 'something': 'else'})

    def test_a_statement_with_something_missing_is_refused(self):
        good = json.loads(json.dumps(self.statement))
        self.assertEqual(code_package.check(good), good)
        for key, bad in (('commit', 'abc'), ('commit', None), ('number', 0), ('number', '7'), ('number', True), ('time', 5),
                         ('package', '../x.mngcode'), ('package', 'MNG-Code-7.zip'), ('games', []), ('games', {'oot': 5}),
                         ('notes', None), ('notes', [{'zh': '修好了', 'en': 'Fixed'}]),
                         ('notes', [{**made.note(7), 'items': [{'zh': '只有中文'}]}]), ('notes', [made.note(7, zh=' ')]),
                         ('notes', [{**made.note(7), 'number': '7'}]), ('carried', []), ('carried', {'short': {}}),
                         ('steps', {}), ('steps', ['x']), ('steps', [{**good['carried']['a' * 64], 'from': 'x'}])):
            with self.assertRaises(code_package.PackageError, msg=(key, bad)):
                code_package.check({**good, key: bad})
        for key, bad in (('offset', -1), ('size', 0), ('size', code_package.MAX_PART + 1), ('sha256', 'x'), ('tree', None),
                         ('offset', True)):
            with self.assertRaises(code_package.PackageError, msg=(key, bad)):
                code_package.check({**good, 'carried': {'a' * 64: {**good['carried']['a' * 64], key: bad}}})
        # what a later release tool may add is no reason to refuse: these Launchers are not updated for it
        code_package.check({**good, 'more': 1, 'notes': [{**made.note(7), 'games': ['oot'], 'items': [
            {'zh': '新的', 'en': 'New', 'games': ['oot']}]}], 'carried': {'a' * 64: {**good['carried']['a' * 64], 'more': 1}}})
        self.assertEqual(code_package.check({k: v for k, v in good.items() if k != 'steps'}).get('steps', []), [])
        for bad in (None, [], {}, {'format': '1'}):
            with self.assertRaises(code_package.PackageError, msg=bad):
                code_package.check(bad)

    def test_the_system_can_read_the_package(self):
        """A ZIP for any tool: a player who opens it that way finds files, not an error."""
        done = subprocess.run(['/usr/bin/unzip', '-tq', str(self.package)], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)


if __name__ == '__main__':
    unittest.main()
