import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT/'games/totk/scripts'), str(ROOT/'tools')]
import subsdk_runtime as rt


class Chain(unittest.TestCase):
    def test_variants_and_veneer(self):
        decoder=rt.cs.Cs(rt.cs.CS_ARCH_ARM64,0)
        decoder.detail=True
        def decode(words):
            raw=struct.pack(f'<{len(words)}I',*words)
            return {i.address:i for i in decoder.disasm(raw,0)}
        # Entry veneer, bootstrap, direct constructor, user veneer.
        code=decode([0x14000001,0x94000004,0x94000004,0x14000004,rt.RET,
                     rt.RET,rt.RET,0x14000001,rt.RET])
        self.assertEqual(rt.crt_entries(code,0,[24]),(20,32))
        with self.assertRaises(ValueError):
            rt.crt_entries(decode([0x14000000]),0,[])
        self.assertEqual(rt.follow_entry(decode([0x10000050,0xd61f0200,rt.RET]),0),8)
        self.assertEqual(rt.follow_entry(decode([0x90000011,0x91003231,0xd61f0220,rt.RET]),0),12)
        # Three loops with a final user call and epilogue.
        code=decode([0x94000006]+[0xd63f0100]*3+[0x94000003,rt.RET,rt.RET,rt.RET])
        self.assertEqual(rt.crt_entries(code,0,[20]),(24,28))

    def test_array_only_abs64_entry(self):
        image=bytearray(0x1000)
        struct.pack_into('<I',image,4,0x100)
        struct.pack_into('<4si',image,0x100,b'MOD0',64)
        for i,pair in enumerate([(5,0x300),(6,0x400),(7,0x600),(8,24),
                                 (25,0x800),(27,8),(0,0)]):
            struct.pack_into('<QQ',image,0x140+16*i,*pair)
        struct.pack_into('<IBBHQQ',image,0x418,0,0x12,0,1,0x280,16)
        struct.pack_into('<QQq',image,0x600,0x800,(1<<32)|257,0)
        self.assertEqual(rt.auto.metadata(image),(0x280,{},{0x800:0x280},[]))
        struct.pack_into('<Q',image,0x198,16)
        with self.assertRaises(ValueError):
            rt.auto.metadata(image)

    def test_chain_policy(self):
        p=dict(hooks=[(64,0,4)],checks=[(64,4)],chainable=True)
        items=[('a',p),('b',p)]
        self.assertIsNone(rt.policy.resolve(items,{}))
        self.assertEqual(rt.policy.chains(items),{64:['a','b']})
        for other in [dict(p,direct=True),dict(p,hooks=[(64,8,2)]),dict(p,chainable=False)]:
            self.assertEqual(rt.policy.resolve([('a',p),('b',other)],{'a':1})[0],'b')

    @unittest.skipUnless(os.getenv('RUN_NATIVE_SUBSDK')=='1','Apple silicon')
    def test_inline_float_and_fallback(self):
        main,patch,group=bytearray(16384),bytearray(),[]
        original=0x11000c00  # add w0,w0,3
        struct.pack_into('<II',main,64,original,rt.RET)
        for slot,fp in [(6,0),(9,1)]:
            image=bytearray(0x5000)
            # Register a callback at main+64 from a real child process.
            init=[0xa9bf7bfd,0xd2c00e20,0xf2800800,0x10000001|((0x400-44)//4<<5),
                  0x52800002|(fp<<5),rt.aot.branch(52,0x800,True),0xa8c17bfd,rt.RET]
            struct.pack_into('<8I',image,32,*init)
            offset=0x20000 if fp else 0
            struct.pack_into('<4I',image,0x400,0xb9400008|offset,
                             0x0b080108 if fp else 0x11001108,0xb9000008|offset,rt.RET)
            job=rt.HEADER.pack(len(image),32,0x800,0,0x1800,0x3000,0,0)+image
            if slot==6:
                links=rt.link.Linker('.')
                links.slot=6
                symbol=b'_ZN2nn2os10ClearEventEPNS0_9EventTypeE'
                links.game_exports={symbol}
                bindings={}
                shadow=links.game_function(image,symbol,bindings)
                self.assertEqual(links.game_function(image,symbol,bindings),shadow)
                links.finish(image,bindings)
                job=rt.HEADER.pack(len(image),32,0x800,1,rt.link.EXT|0x1800,0x3000,0,0)+image
                job+=struct.pack('<II',0x3000,shadow)
            else:
                struct.pack_into('<Q',image,0x4100,73)
                job=rt.private_bss(job[:32]+image,0x4000,0x5000)
            result=rt.run(job)
            if slot==9:
                result=bytearray(result)
                struct.pack_into('<Q',result,rt.result_offset(result)+0x1100,111)
            self.assertEqual(struct.unpack_from('<5I',result),(1,64,0x400,fp,52))
            plan=dict(service=(job,result),name='chain',chainable=True,hooks=[(64,0x400,original)],
                      checks=[(64,original)],writes=[],float={0x400} if fp else set(),
                      pointers={},constants={})
            group.append((f'subsdk{slot}',plan,image))
        rt.aot.emit(main,patch,len(main),None,dict(checks=[],group=group))
        with tempfile.TemporaryDirectory() as tmp:
            exe,path=Path(tmp)/'probe',Path(tmp)/'main'
            path.write_bytes(main+patch)
            subprocess.run(['xcrun','clang','-O2','-I',rt.SERVICE.parent,
                            ROOT/'tests/subsdk_chain_probe.c','-o',exe],check=True)
            for mask in range(4):
                subprocess.run([exe,path,str(mask)],check=True,timeout=20)

    @unittest.skipUnless(os.getenv('RUN_NATIVE_SUBSDK')=='1','Apple silicon')
    def test_direct_b_and_bl(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe,path=Path(tmp)/'probe',Path(tmp)/'main'
            subprocess.run(['xcrun','clang','-O2','-I',rt.SERVICE.parent,
                            ROOT/'tests/subsdk_chain_probe.c','-o',exe],check=True)
            for call in (False,True):
                main,patch,group=bytearray(0x3ae0000),bytearray(),[]
                original=rt.aot.branch(64,128,call)
                struct.pack_into('<4I',main,60,0xa9bf7bfd if call else 0xd503201f,
                                 original,0xa8c17bfd,rt.RET)
                struct.pack_into('<2I',main,128,0x11000c00,rt.RET)
                for slot in (6,9):
                    image=bytearray(0x5000)
                    redirect=rt.aot.branch(64,len(main)+4096+0x400,call)
                    # Load the main mapping and store the computed B/BL.
                    struct.pack_into('<7I',image,32,0xf0000009,0xf9400129,
                                     0x52800008|((redirect&65535)<<5),
                                     0x72a00008|((redirect>>16)<<5),0xb9004128,rt.RET,0)
                    struct.pack_into('<2I',image,0x400,0x11001000 if slot==6 else 0x0b000000,rt.RET)
                    job=rt.HEADER.pack(len(image),32,0,0,0x1800,0x3000,0x3000,0x3010)+image
                    result=rt.run(job,1,main)
                    self.assertEqual(struct.unpack_from('<5I',result),(1,64,0x400,0 if call else 3,original))
                    plan=dict(name='pipeline',service=(job,result),direct=True,chainable=True,direct_chain={64},
                              jumps=[] if call else [64],hooks=[(64,0x400,original)],
                              checks=[(64,original)],writes=[],float=set(),pointers={},constants={})
                    group.append((f'subsdk{slot}',plan,image))
                rt.aot.emit(main,patch,len(main),None,dict(checks=[],group=group))
                path.write_bytes(main+patch)
                for mask in range(4):
                    subprocess.run([exe,path,str(mask),'direct'],check=True,timeout=20)
