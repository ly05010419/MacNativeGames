from pathlib import Path
from unittest.mock import patch
import json
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'games/totk/scripts'))
import subsdk_policy as policy
import subsdk_runtime as rt


def plan(site):
    return dict(direct=True,checks=[(site,0)],hooks=[(site,4,0)],writes=[])


class Policy(unittest.TestCase):
    def test_order_and_cycle(self):
        slots=['subsdk6','subsdk9']
        cfg={'order':slots[::-1]}
        self.assertEqual(policy.order(slots,cfg),slots[::-1])
        self.assertEqual(policy.order(slots,cfg,{'subsdk9':{'subsdk6'}}),slots)
        cfg['requires']={'subsdk6':['subsdk9'],'subsdk9':['subsdk6']}
        self.assertEqual(policy.order(slots,cfg),slots[::-1])
        self.assertEqual(list(policy.components(slots,cfg)),[slots])
        cfg['requires']['subsdk6'].append('subsdk4')
        self.assertEqual(policy.order(slots+['subsdk4'],cfg),['subsdk4',*slots[::-1]])

    def test_direct_opt_in(self):
        a,b=plan(64),plan(64)
        for item in (a,b):
            policy.configure(item,{'direct_chain':[64]})
        pair=[('a',a),('b',b)]
        self.assertIsNone(policy.resolve(pair,{}))
        b['jumps']=[64]
        self.assertFalse(policy.chains(pair))
        a['jumps']=[64]
        self.assertIsNone(policy.resolve(pair,{}))
        policy.configure(a,{'direct_chain':[64],'chain':False})
        self.assertFalse(policy.chains(pair))
        with tempfile.TemporaryDirectory() as d:
            (Path(d)/'subsdk.json').write_text('{"direct_chain":[65]}')
            with self.assertRaises(ValueError):
                policy.load(Path(d))

    def test_conflict_and_helper(self):
        items=[('subsdk9',plan(80)),('subsdk6',plan(80))]
        with self.assertRaisesRegex(ValueError,'equal priority'):
            policy.resolve(items,{})
        self.assertEqual(policy.resolve(items,{'subsdk6':10})[0],'subsdk9')
        items[1][1]['hooks']=[]
        self.assertEqual(policy.resolve(items,{'subsdk9':10})[0],'subsdk6')

    def test_external_module_conflict(self):
        a,b=plan(16),plan(32)
        for p in (a,b):
            p['module_writes']=[dict(owner=11,site=32)]
        self.assertEqual(policy.resolve([('a',a),('b',b)],{'a':-4})[0],'a')
        b['module_writes'][0]['owner']=10
        self.assertIsNone(policy.resolve([('a',a),('b',b)],{}))

    def test_raw_edit_visible_to_later_import(self):
        linker=rt.link.Linker()
        linker.publish(11,[(b'shared',128,b'abcd')])
        linker.edits={11:{130:(6,ord('X'))}}
        image=bytearray(32)
        at=linker.bind(image,b'shared',{})
        self.assertEqual(image[at:at+4],b'abXd')
        self.assertEqual(linker.required,[6])

    def test_invalid_edit(self):
        for offset in (-1,0xffffffff):
            with self.assertRaises(ValueError):
                rt.link.declarations(dict(writes={'subsdk9':[
                    dict(module='sdk',offset=offset,hex='1122')]}),'subsdk9')

    def test_priority_rediscovery(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            paths=[root/name for name in ('subsdk6','subsdk7','subsdk9')]
            for p in paths:
                p.write_bytes(b'test')
            cfg={'priority':{'subsdk9':9},'requires':{'subsdk7':['subsdk6']}}
            (root/'subsdk.json').write_text(json.dumps(cfg))
            def identify(p,*args,**kwargs):
                return {'slot':p.name},plan(40 if p.name=='subsdk7' else 80)
            with patch.object(rt.link,'dependencies',return_value={p.name:set() for p in paths}), \
                 patch.object(rt.link.Linker,'begin'),patch.object(rt.link.Linker,'commit'), \
                 patch.object(rt.auto,'identify',side_effect=identify) as probe:
                report,profile=rt.identify_group(paths,rt.aot.V143,bytes(100))
            self.assertEqual(probe.call_count,4)
            self.assertEqual(report['order'],['subsdk9'])
            self.assertEqual(len(report['rejected']),2)
            self.assertEqual(profile['checks'],[(80,0)])

    def test_patch_file_priority(self):
        plugins=[dict(slot='subsdk9',protected_sites=[64],priority=10)]
        patches={'exefs/a.ips':[(67,b'xy')],'exefs/b.pchtxt':[(68,b'x')]}
        ranks={'exefs/a.ips':5,'exefs/b.pchtxt':1}
        self.assertEqual(set(policy.patch_conflicts(plugins,patches,ranks)),{'exefs/a.ips'})
        ranks['exefs/a.ips']=20
        self.assertEqual(set(policy.patch_conflicts(plugins,patches,ranks)),{'subsdk9','exefs/b.pchtxt'})
        with self.assertRaises(ValueError):
            policy.patch_conflicts(plugins,patches,{})
