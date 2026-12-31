"""Service result protocol tests, without running third party code."""
import re
import struct
import sys
import subprocess
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'games/totk/scripts'))
import subsdk_runtime as runtime


class Service(unittest.TestCase):
    job = runtime.HEADER.pack(0x5000,32,64,0,0x1800,0x3000,0,0)
    def record(self):
        buf = bytearray(runtime.RESULT+0x2000+65536)
        struct.pack_into('<5I',buf,0,1,0x128,0x100,1,0x200)
        struct.pack_into('<Q',buf,260+0x28,runtime.MAIN+0x110)
        return bytes(buf)

    def test_double_run_mismatch_timeout_and_failure(self):
        data = self.record()
        ok = subprocess.CompletedProcess([],0,data)
        for other in [data[:-1], data[:-1]+b'1', None, 'timeout']:
            result = subprocess.CompletedProcess([],1 if other is None else 0,other)
            if other == 'timeout':
                result = subprocess.TimeoutExpired([],6)
            with patch.object(subprocess,'run',side_effect=[None,ok,result]):
                with self.assertRaises(ValueError):
                    runtime.run(self.job)
        with patch.object(subprocess,'run',side_effect=[None,ok,ok]):
            self.assertEqual(runtime.run(self.job),data)

    def test_dynamic_store(self):
        def record(v,tag=4,site=0x3569000):
            buf=bytearray(self.record())
            struct.pack_into('<4I',buf,4,site,v,tag,0)
            return runtime.stable_result(bytes(buf),True)
        self.assertEqual(record(1),record(42))
        for changed in (record(256),record(1,5),record(1,4,0x3569004),record(1,4,64)):
            self.assertNotEqual(record(1),changed)
        self.assertEqual(len(runtime.link.SDK),22)
        self.assertIn(b'_ZN2nn2oe18GetDesiredLanguageEv',runtime.link.SDK)

    def test_record_parsing(self):
        with patch.object(runtime,'packet',return_value=self.job), \
             patch.object(runtime,'run',return_value=self.record()):
            hooks, helpers, info, job, result = runtime.discover(bytes(0x5000),{256:1,512:2},32,{1:1},[40],2,0x1800,0x3000,None)
            self.assertEqual(hooks,[(512,0x128,256,True)])
            self.assertEqual(helpers,{0x3028:0x110})
            self.assertEqual(info['constructors'],['0x28'])
            with self.assertRaises(ValueError):
                runtime.discover(bytes(0x5000),{},32,{1:1},[40],2,0x1800,0x3000,None)

    def test_missing_metadata_rejected(self):
        with self.assertRaises(ValueError):
            runtime.discover(bytearray(256),{},0,{},[],2,16,32,None)

    def test_call_replacement_and_page_alignment(self):
        aot = runtime.aot
        for rw in (0x2000,0x3000,0x8000,0x11000):
            image = bytes(rw+4096)
            job = runtime.HEADER.pack(len(image),32,0,0,0x1800,rw,rw,rw+16)+image
            record = bytes(runtime.RESULT+4096+65536)
            main, patch = bytearray(512), bytearray(33)
            original = aot.branch(64,128,True)
            struct.pack_into('<I',main,64,original)
            plan = dict(service=(job,record),hooks=[(64,32,original)],direct=True,
                        checks=[(64,original)],name='test',writes=[])
            plan['service'] = (job,struct.pack('<I',1)+record[4:])
            aot.emit(main,patch,4096,image,dict(checks=[],group=[('subsdk6',plan,image)]))
            distance = aot.word(patch,len(patch)-0xc010+0x9004)
            module = ((4096+len(patch)-distance+len(job)+len(record)+rw+16383) & -16384)-rw
            self.assertEqual((module+rw)%16384,0)
            wrapper = 64 + ((aot.word(main,64)&0x3ffffff)<<2)
            self.assertEqual(aot.word(main,64),aot.branch(64,wrapper,True))
            self.assertEqual(aot.word(patch,wrapper+16-4096),aot.branch(wrapper+16,module+32))
            self.assertEqual(patch[-96:-88],b'EXLSVC04')

    def test_main_relative_indirect_call(self):
        cs = runtime.cs
        decoder = cs.Cs(cs.CS_ARCH_ARM64,0)
        decoder.detail = True
        # adrp x8,0x3000 / ldr x8,[x8] / add x8,x8,64 / blr x8 / ret
        raw = struct.pack('<5I',0xf0000008,0xf9400108,0x91010108,0xd63f0100,runtime.RET)
        code = {i.address:i for i in decoder.disasm(raw,0)}
        runtime.auto.validate_calls(code,[0],struct.pack('<Q',runtime.MAIN),0x3000)
        with self.assertRaises(ValueError):
            runtime.auto.validate_calls(code,[0],bytes(8),0x3000)

    def test_the_loader_takes_only_the_packets_the_builder_writes(self):
        root = Path(runtime.__file__).resolve().parents[1]
        written = set(re.findall(r"EXLSVC\d\d", (root/'scripts/subsdk_emit.py').read_text()))
        taken = set(re.findall(r"EXLSVC\d\d", (root/'runtime/subsdk_start.h').read_text()))
        self.assertEqual(taken, written)

    def test_missing_direct_snapshot(self):
        job = runtime.HEADER.pack(0x5000,32,0,0,0x1800,0x3000,0x3100,0x3200)
        with self.assertRaisesRegex(ValueError,'snapshot'):
            runtime.run(job,main=bytes(128))

    def test_function_merge(self):
        image=bytearray(256)
        struct.pack_into('<I',image,4,128)
        image[128:132]=b'MOD0'
        struct.pack_into('<ii',image,144,32,60)
        struct.pack_into('<4sIIiiii',image,160,bytes.fromhex('011b033b'),0,2,-144,0,-96,0)
        changes={16:1,28:2,68:3}
        self.assertEqual(runtime.aot.function_groups(image,changes),{16:[16,28],64:[68]})
        image[24]=77
        runtime.aot.merge_functions(image,changes)
        self.assertEqual(image[24],77)
        self.assertEqual([image[i] for i in changes],[1,2,3])
        before=image[:]
        with self.assertRaises(ValueError):
            runtime.aot.merge_functions(image,{16:2,256:3})
        self.assertEqual(image,before)

    def test_conditional_replay(self):
        for op,width in [(0x54000000,19),(0xb4000001,19),(0x36000001,14)]:
            original=op|(((1<<width)-3)<<5)
            body=runtime.aot.wrapper(0x8000,64,original,(0x10000,False),{},{},0x14000)
            end=0x8000+len(body)
            self.assertEqual(struct.unpack_from('<3I',body,len(body)-12),
                (op|(2<<5),runtime.aot.branch(end-8,68),runtime.aot.branch(end-4,52)))

    def test_installer_adr_add(self):
        decoder=runtime.cs.Cs(runtime.cs.CS_ARCH_ARM64,0)
        decoder.detail=True
        raw=struct.pack('<4I',0x10000090,0x91004210,0xf9400211,runtime.RET)
        code={i.address:i for i in decoder.disasm(raw,0)}
        self.assertTrue(runtime.auto.installer(code,0,{32:b'exl_inline_hook_impl'}))
        self.assertFalse(runtime.auto.installer(code,0,{16:b'exl_inline_hook_impl'}))

    def test_local_veneer_control_flow(self):
        decoder=runtime.cs.Cs(runtime.cs.CS_ARCH_ARM64,0)
        decoder.detail=True
        for op in (0xd61f0200,0xd63f0200):
            raw=struct.pack('<5I',0x10000070,op,runtime.RET,0x1b017c00,runtime.RET)
            code={i.address:i for i in decoder.disasm(raw,0)}
            runtime.auto.closure(code,[0],raw,len(raw),len(raw),{},True)
            runtime.auto.validate_calls(code,[0],b'',len(raw))
            with self.assertRaises(ValueError):
                runtime.auto.closure(code,[0,4],raw,len(raw),len(raw),{},True)

    def test_literal_relocation(self):
        for op,load in [(0x18000003,0xb9400063),(0x58000003,0xf9400063),(0x98000003,0xb9800063)]:
            body=runtime.aot.wrapper(0x8000,64,op|(4<<5),(0x10000,False),{},{},0x14000)
            self.assertEqual(struct.unpack_from('<II',body,len(body)-12),(0x91014063,load))

    def test_scalar_canonicalization(self):
        payload=runtime.private_bss(self.job+bytes(0x5000),0x4000,0x5000)
        def normalized(n,at=0x4000):
            buf=bytearray(self.record())
            struct.pack_into('<Q',buf,260+at-0x3000,n)
            return runtime.stable_result(buf,False,payload)
        self.assertEqual(normalized(7),normalized(12345))
        for value in (0,0x7100000000,0x7200000100):
            self.assertNotEqual(normalized(7),normalized(value))
        for at in (0x3000,0x5000):
            self.assertNotEqual(normalized(7,at),normalized(8,at))

    def test_relr(self):
        image=bytearray(1024)
        struct.pack_into('<QQ',image,32,128,0b1011)
        struct.pack_into('<4Q',image,128,16,64,0,100)
        tags={35:16,36:32,37:8}
        self.assertEqual(runtime.auto.packed_relative(image,tags),{128:16,136:64,152:100})
        for bad in (3,130,1024):
            struct.pack_into('<Q',image,32,bad)
            with self.assertRaises(ValueError):
                runtime.auto.packed_relative(image,tags)

    def test_optional_runtime_guards(self):
        import patch_sites
        groups=patch_sites.optional_plugin_sites(runtime.aot.V143)
        self.assertEqual(groups[0x562a64],'slowmo_bounce')
        self.assertNotIn(0x3e5658,groups)
        self.assertEqual(set(groups.values()),{'secondary_animation','slowmo_bounce','fade_increment','physics_steps','no_anim_slots','incomplete_model'})
