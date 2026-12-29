"""Compile the actual TOTK lookup paths without Objective-C or a GPU."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'
CC = shutil.which('clang') or shutil.which('cc')


@unittest.skipUnless(CC, 'no C compiler')
class PoolIndexCache(unittest.TestCase):
    def test_cache(self):
        source = (NVN / 'nvn_mtl.m').read_text()
        with tempfile.TemporaryDirectory() as folder:
            # Keep both the configuration switches and differential verifiers in the probe.
            parts = []
            for start, stop in [('static pidx g_pools;', 'static NSMutableArray *g_keep;'),
                                ('static pidx_ent *pool_query(', '/* pool_lookup that answers')]:
                i = source.index(start)
                parts.append(source[i:source.index(stop, i)])
            Path(folder, 'lookup.inc').write_text('\n'.join(parts))
            program = Path(folder, 'probe')
            subprocess.run([CC, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-pthread',
                            f'-I{NVN}', f'-I{folder}', str(Path(__file__).with_name('pool_index_cache.c')),
                            '-o', str(program)], check=True)
            for tls, hashed, query in [('1', '1', '1'), ('1', '0', '1'), ('0', '1', '1'), ('1', '1', '0')]:
                with self.subTest(tls=tls, hashed=hashed, query=query):
                    env = dict(os.environ, TOTK_POOL_TLS=tls, TOTK_POOL_HASH=hashed,
                               TOTK_POOL_QUERY_CACHE=query, TOTK_POOL_TLS_CHECK='1',
                               TOTK_POOL_QUERY_CACHE_CHECK='1')
                    subprocess.run([program], env=env, check=True, timeout=60)


if __name__ == '__main__':
    unittest.main()
