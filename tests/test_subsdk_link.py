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
from subsdk_link import Linker,EXT


class Linking(unittest.TestCase):
    def test_binding_alias_and_missing(self):
        links=Linker()
        links.publish(6,[(b'a',32,b'abcd'),(b'b',32,b'abcd')])
        image=bytearray(256)
        bindings={}
        self.assertEqual(links.bind(image,b'a',bindings),links.bind(image,b'b',bindings))
        with self.assertRaises(ValueError):
            links.bind(image,b'missing',bindings)

    def test_import_plt_and_got(self):
        decoder=rt.cs.Cs(rt.cs.CS_ARCH_ARM64,0)
        decoder.detail=True
        # ADRP x16 / LDR x17 / ADD x16 / BR x17.
        for tail,compact in [(True,False),(False,False),(True,True)]:
            ops=[0x10018010,0xf9400211] if compact else [0xf0000010,0xf9400211,0x91000210]
            ops.extend([0xd61f0220] if tail else [0xd63f0220,rt.RET])
            raw=struct.pack(f'<{len(ops)}I',*ops)
            code={i.address:i for i in decoder.disasm(raw,0)}
            imports={0x3000:0x730000004}
            state=struct.pack('<Q',imports[0x3000])
            rt.auto.closure(code,[0],raw+bytes(0x4000),0x1000,0x3000,{},True,imports)
            rt.auto.validate_calls(code,[0],state,0x3000,imports)
            with self.assertRaises(ValueError):
                rt.auto.validate_calls(code,[0],bytes(8),0x3000,imports)

    def test_dynamic_exports(self):
        # NSO string and symbol tables are relative to rodata.
        raw=bytearray(256)
        struct.pack_into('<4I',raw,0x90,0,8,16,48)
        image=bytearray(384)
        image[128:136]=b'counter\0'
        image[256:260]=b'abcd'
        for off,info in ((144,0x11),(168,0x12)):
            struct.pack_into('<IBBHQQ',image,off,0,info,0,1,256,4)
        with patch.object(rt.link,'Nso') as nso:
            from types import SimpleNamespace
            nso.return_value.segments=[SimpleNamespace(address=k) for k in (0,128,256)]
            nso.return_value.image.return_value=image
            self.assertEqual(list(rt.link.exported(raw)),[(b'counter',256,b'abcd')])

    def make_job(self,links,slot):
        links.slot=slot
        links.extra=[(11,45,b'abcde')] if slot==6 else [(6,0x30c1,b'xyz')]
        # A relocated provider function calls strlen through its own GOT,
        # reads its initialized string and increments a private global.
        plus7=struct.pack('<16I',0xa9bf7bf3,0x2a0003f3,0xf0000009,0x9102c120,
                          0xf9401530,0xd63f0200,0xf0000009,0xb940a92a,
                          0x0b130000,0x1100054a,0xb900a92a,
                          # Re-enter the current initializer via the forward GOT,
                          # then undo the increment to preserve the external ABI.
                          0xf9401930,0xd63f0200,0x51000400,0xa8c17bf3,rt.RET)
        image=bytearray(0x5000)
        bindings={}
        fixes=[(0x3000,links.bind(image,b'sdk_data',bindings))]
        # x19 points to writable state. Increment the imported SDK word.
        code=[0xa9bf7bf3,0xf0000013,0xf9400268,0xb9400109,0x11000529,0xb9000109]
        def call(index):
            off=0x3000+8*len(fixes)
            fixes.append((off,0xffffffff-index))
            code.extend([0xf9400270|((off-0x3000)<<7),0xd63f0200])
        if slot==6:
            image[0x500:0x500+len(plus7)]=plus7
            image[0x30b0:0x30b8]=b"1234567\0"
            # Export 42, allocate a TLS slot and set it to 42.
            code.extend([0xd2800549,0xf9004269,0x91024260,0xd2800001])
            call(18)
            code.extend([0xb9409260,0xd2800541])
            call(21)
            # calloc(4, 8), store a byte, keep the result.
            code.extend([0xd2800080,0xd2800101])
            call(14)
            code.extend([0xf9004e60,0x52800c69,0x39000009])
            # exl_write_module(11,53,&counter,3)
            code.extend([0xd2800160,0xd28006a1,0x91020262,0xd2800063])
            call(32)
            fixes.append((0x3028,0xffffffff-6))
            fixes.append((0x3038,links.bind(image,b'future',bindings)))
            fixes.append((0x3030,links.function(image,b'back',bindings)))
        else:
            struct.pack_into('<2I',image,0x600,0x11000400,rt.RET)
            fixes.append((0x3008,links.bind(image,b'plugin_data',bindings)))
            code.extend([0xf9400668,0xb9400109,0x11000529,0xb9000109])
            fixes.append((0x3010,links.function(image,b'plus7',bindings)))
            code.extend([0x52800460,0xf9400a70,0xd63f0200,0xb900a260])
        code.extend([0xa8c17bf3,rt.RET])
        # Both guest registers must be readable in the isolated service.
        code[1:1]=[0xd53bd04a,0xd53bd06b,0xd51bd04a]
        struct.pack_into(f'<{len(code)}I',image,32,*code)
        # Callback: store TLS supplied in x0 and return both slots in x0/x1.
        struct.pack_into('<4I',image,0x400,0xd51bd040,0xd53bd040,0xd53bd061,rt.RET)
        links.finish(image,bindings)
        job=rt.HEADER.pack(len(image),32,0x800,len(fixes),rt.FULL|EXT|rt.TP|0x1800,0x3000,0,0)
        job+=image+b''.join(struct.pack('<II',*fix) for fix in fixes)
        with patch.object(rt,'packet',return_value=job):
            _,_,report,job,result=rt.discover(image,{},32,True,[],2,0x1800,0x3000,bytes(rt.MAIN_SIZE),links)
        plan=dict(service=(job,result),checks=[],hooks=[],writes=[],peer_updates=report.get('peer_updates',[]),module_writes=report['module_writes'])
        exports=[(b'plugin_data',0x3080,bytes(8))] if slot==6 else []
        functions=[(b'plus7',0x500,plus7)] if slot==6 else []
        with patch.object(rt.link,'exported',side_effect=lambda raw,kind=1: exports if kind==1 else functions):
            links.commit(b'',plan)
        return f'subsdk{slot}',plan,image

    @unittest.skipUnless(os.getenv('RUN_NATIVE_SUBSDK')=='1','requires Apple silicon service')
    def test_linked_startup(self):
        links=Linker()
        links.images[11]=(bytes(64),16)
        links.publish(11,[(b'sdk_data',32,struct.pack('<I',10))])
        links.publish(9,[(b'future',0x30a0,bytes(4))])
        links.functions[b'back']=(9,0x600,b'')
        group=[self.make_job(links,slot) for slot in (6,9)]
        self.assertEqual(links.values[11,32,4],struct.pack('<I',12))
        self.assertEqual(links.values[6,0x3080,8],struct.pack('<Q',43))
        main,blob=bytearray(0x3af0000),bytearray()
        rt.aot.emit(main,blob,len(main),None,dict(checks=[],group=group))
        with tempfile.TemporaryDirectory() as tmp:
            exe,path=Path(tmp)/'probe',Path(tmp)/'main'
            path.write_bytes(main+blob)
            subprocess.run(['xcrun','clang','-O2','-I',rt.SERVICE.parent,
                            ROOT/'tests/subsdk_link_probe.c','-o',exe],check=True)
            for mode in ('ok','disable','disable9'):
                subprocess.run([exe,path,mode],check=True,timeout=20)
