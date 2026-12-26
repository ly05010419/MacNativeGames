import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT/'games/totk/scripts'), str(ROOT/'tools')]
import subsdk_runtime as rt


class Group(unittest.TestCase):
    def test_constructor_variants(self):
        decoder = rt.cs.Cs(rt.cs.CS_ARCH_ARM64,0)
        decoder.detail = True
        # Bootstrap BL, optional constructor loops, user BL/RET or tail B.
        for loop_count in (0,1,2):
            for tail in (True,False):
                seq = [0x94000008]+[0xd63f0100]*loop_count
                seq += [rt.aot.branch(4*len(seq),36,not tail),rt.RET]
                seq += [rt.RET]*(10-len(seq))
                code = {i.address:i for i in decoder.disasm(struct.pack('<10I',*seq),0)}
                self.assertEqual(rt.crt_entries(code,0,[]),(32,36))
                if not loop_count:
                    with self.assertRaises(ValueError):
                        rt.crt_entries(code,0,[32])

    def test_conflicts(self):
        a = dict(hooks=[(64,32,0)], writes=[], checks=[(128,0)])
        for site in (64,128):
            b = dict(hooks=[], writes=[dict(site=site)], checks=[])
            with self.assertRaisesRegex(ValueError,'conflict'):
                rt.validate_group([('subsdk6',a),('subsdk9',b)])

    def test_far_and_invalid(self):
        pages = 0x3ae1
        far = {64:0x90000010 | (pages&3)<<29 | (pages>>2)<<5,
               68:0x91000210 | (256<<10),72:0xd61f0200}
        def decode(words):
            return rt.decode_words(words,bytes(128),0x3000,{256})
        self.assertEqual(decode(far)[0]['far'],256)
        for ins in (far[64],far[72],0xd4000001,0x52800032,0x17ffffff-64):
            with self.assertRaises(ValueError):
                decode({64:ins})

    @unittest.skipUnless(os.getenv('RUN_NATIVE_SUBSDK')=='1','requires Apple silicon service')
    def test_native_replay_and_fallback(self):
        main = bytearray(0x3af0000)
        group = []
        for offset in (0,256):
            struct.pack_into('<I',main,0x3568000+offset,0x12345678)
        for site in (64,128):
            struct.pack_into('<II',main,site,0xd503201f,0xd503201f)
        for slot,site in [('subsdk6',64),('subsdk9',128)]:
            # Read the snapshot pointer and store MOV W0,#1 and RET.
            image = bytearray(0x5000)
            code = [0xf0000008,0xf9400108]
            for offset,ins in [(site,0x52800020),(site+4,rt.RET)]:
                code.extend([0x52800009|((ins&65535)<<5),0x72a00009|((ins>>16)<<5),
                             0xb9000109|(offset<<8)])
            # Install 24 BL redirects per job into a RET in plugin text.
            first = 0x1000 if slot=='subsdk6' else 0x2000
            for offset in range(first,first+96,4):
                ins = rt.aot.branch(offset,0x3ae1000+0x400,True)
                code.extend([0x52800009|((ins&65535)<<5),0x72a00009|((ins>>16)<<5),
                             0xb9000109|(offset<<8)])
            struct.pack_into('<I',image,0x400,rt.RET)
            code.extend([0x52807809,0x72bacbe9])  # RET as data
            # Add 0x3569000 to the main pointer, then write 32 data words.
            code.extend([0xd2a0000a|(0x356<<5),0x9140254a,0x8b0a0108])
            data = 0 if slot=='subsdk6' else 256
            code.extend(0xb9000109|((data+4*i)<<8) for i in range(32))
            code.append(0xf9000108|((data+128)<<7))  # store main pointer
            # STRB at odd offsets in initialized rodata and BSS.
            store = 0x39000149|((data+3)<<10)
            code.extend([0xd140050a,store,0x9154010a,store])
            code.append(rt.RET)
            struct.pack_into(f'<{len(code)}I',image,32,*code)
            job = rt.HEADER.pack(len(image),32,0,0,rt.FULL|0x1800,0x3000,0x3000,0x3020)+image
            with patch.object(rt,'packet',return_value=job):
                hooks,_,report,_,result = rt.discover(image,{0x400},32,[],[],2,0x1800,0x3000,main)
            self.assertEqual(len(report['writes']),38)
            self.assertEqual(sum(bool(w.get('data')) for w in report['writes']),36)
            self.assertEqual(len(hooks),24)
            plan = dict(name='probe',direct=True,service=(job,result),checks=[],hooks=[(s,c,o) for o,s,c,_ in hooks],writes=report['writes'])
            group.append((slot,plan,image))
        blob = bytearray()
        rt.aot.emit(main,blob,len(main),None,dict(checks=[],group=group))
        with tempfile.TemporaryDirectory() as tmp:
            exe, path = Path(tmp)/'probe', Path(tmp)/'main'
            with path.open('wb') as f:
                f.write(main)
                f.write(blob)
            subprocess.run(['xcrun','clang','-O2','-I',rt.SERVICE.parent,
                            ROOT/'tests/subsdk_group_probe.c','-o',exe],check=True)
            for mode in ('ok','fail','disable','dynamic','crash','hang'):
                result = subprocess.run([exe,path,mode],check=True,timeout=20,
                                        stderr=subprocess.PIPE,text=True)
                reason = {'fail':'startup result mismatch','hang':'timeout','crash':'child crashed'}.get(mode)
                if reason:
                    self.assertIn('subsdk6 verification failed: '+reason, result.stderr)
                    self.assertIn('subsdk9 verified', result.stderr)

    @unittest.skipUnless(os.getenv('RUN_NATIVE_SUBSDK')=='1','requires Apple silicon service')
    def test_gameplay_import_tokens(self):
        image=bytearray(0x5000)
        struct.pack_into('<I',image,32,rt.RET)
        links=rt.link.Linker()
        links.slot=6
        links.finish(image,{})
        ids=[13+rt.link.EXTRA.index(n) for n in rt.link.SDK]
        fixes=b''.join(struct.pack('<II',0x3000+8*k,0xffffffff-i) for k,i in enumerate(ids))
        job=rt.HEADER.pack(len(image),32,0x800,len(ids),rt.link.EXT|0x1800,0x3000,0,0)+image+fixes
        result=rt.run(job)
        self.assertEqual(struct.unpack_from(f'<{len(ids)}Q',result,rt.result_offset(result)),
                         tuple(0x7300000000+i for i in ids))
