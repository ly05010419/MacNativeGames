"""Native DT_INIT service for trusted exlaunch NSOs (macOS arm64)."""
import subsdk_layout as layout
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

import capstone as cs
import subsdk_discovery as auto
import subsdk_link as link
import subsdk_policy as policy
import subsdk_emit as aot
from subsdk_discovery import require, operand

SERVICE = Path(__file__).resolve().parents[1]/'runtime/subsdk_service.h'
MAIN = 0x7100000000
HEADER = struct.Struct("<8I")
RESULT = 260
MAIN_INPUT = layout.SW1.rw
MAIN_SIZE = layout.SW1.size
FULL = 1 << 31
TP = 1 << 29


def result_offset(result):
    return max(RESULT, 4+16*aot.word(result,0))


RET = 0xd65f03c0
TRAP = 0xd4200000


def follow_entry(code,pc):
    """Resolve branch veneers without changing the guest entry itself."""
    seen=set()
    while pc in code:
        op=code[pc]
        if op.mnemonic in ('adr','adrp'):
            reg,target=operand(op,0),operand(op,1)
            nxt=code.get(pc+4)
            if nxt and nxt.mnemonic=='add' and operand(nxt,0)==operand(nxt,1)==reg and isinstance(operand(nxt,2),int):
                target+=operand(nxt,2)
                nxt=code.get(pc+8)
            if not (nxt and nxt.mnemonic=='br' and operand(nxt,0)==reg and reg in ('x16','x17')):
                break
        elif op.mnemonic in ('b','bti','nop'):
            target=operand(op,0) if op.mnemonic=='b' else pc+4
        else:
            break
        require(pc not in seen,'cyclic entry veneer')
        seen.add(pc)
        pc=target
    require(pc in code,'entry outside plugin')
    return pc


def crt_entries(code,entry,constructors):
    entry=follow_entry(code,entry)
    seq=[]
    for pc in range(entry,entry+2048,4):
        ins=code.get(pc)
        require(ins is not None,'unknown exlaunch CRT')
        seq.append(ins)
        if ins.mnemonic in ('b','ret'):
            break
    calls=[operand(i,0) for i in seq if i.mnemonic=='bl']
    if seq[-1].mnemonic=='b':
        calls.append(operand(seq[-1],0))
    else:
        require(seq[-1].mnemonic=='ret','unterminated CRT')
    loops=sum(i.mnemonic=='blr' for i in seq)
    # Some CRTs emit direct constructor calls between bootstrap and user code.
    direct=bool(constructors) and len(calls)==len(constructors)+2 and all(
        a==b or follow_entry(code,a)==follow_entry(code,b)
        for a,b in zip(calls[1:-1],constructors))
    require((len(calls)==2 and (loops in (1,2,3) or not constructors and not loops))
            or (direct and not loops),'ambiguous bootstrap or constructor loops')
    bootstrap,user=(follow_entry(code,i) for i in (calls[0],calls[-1]))
    require(bootstrap!=user and bootstrap not in constructors,'ambiguous bootstrap or user entry')
    return bootstrap,user


def find_pool(code,user):
    matches=set()
    for at in range(user,user+128,4):
        ins=code.get(at)
        if not ins or ins.mnemonic in ('b','ret'):
            break
        if ins.mnemonic!='bl':
            continue
        pool=follow_entry(code,operand(ins,0))
        body=[]
        for pc in range(pool,pool+192,4):
            op=code.get(pc)
            if not op:
                break
            body.append(op)
            if op.mnemonic in ('ret','b'):
                break
        if (body and body[-1].mnemonic in ('b','ret')
                and sum(i.mnemonic=='bl' for i in body) in (1,2)
                and any(i.mnemonic in ('ldr','ldur','adr','adrp') and operand(i,0)=='x1' for i in body)
                and any(i.mnemonic=='mov' and operand(i,0) in ('x2','w2') and isinstance(operand(i,1),int)
                        and operand(i,1)>=4096 and operand(i,1).bit_count()==1 for i in body)):
            matches.add(pool)
    require(len(matches)==1,'unknown or ambiguous hook pool initializer')
    return matches.pop()


def packet(image, code, entry, refs, constructors, text, data, linker=None):
    """Prepare a private NSO image; replace platform services, never user callbacks."""
    require(0 < text <= data < len(image) <= 0x200000 and data%4096==0 and len(image)%8==0, 'unsupported module extent')
    image = bytearray(image)
    mod = aot.word(image, 4)
    dyn = mod + struct.unpack_from('<i', image, mod+4)[0]
    tags = {}
    for at in range(dyn, dyn+4096, 16):
        k,v = struct.unpack_from('<QQ', image, at)
        if not k:
            break
        tags[k] = v
    require(all(c in code for c in constructors), 'unresolved constructor')
    targets = {operand(i,0) for i in code.values() if i.mnemonic == 'bl'}
    installers=set()
    if refs:
        for target in targets:
            if target not in code:
                continue
            try:
                resolved=follow_entry(code,target)
            except ValueError:
                continue
            if auto.installer(code,resolved,refs):
                installers.add(resolved)
    require(len(installers)==(1 if refs else 0), 'ambiguous inline installer')
    hook = installers.pop() if installers else 0
    # The supported CRT performs preinit and init-array loops inside DT_INIT.
    bootstrap,user = crt_entries(code,entry,constructors)
    if not tags.get(12):
        # Array-only entry cannot also iterate the array containing itself.
        crt=follow_entry(code,entry)
        for pc in range(crt,crt+2048,4):
            op=code[pc]
            require(op.mnemonic!='blr','recursive array-only CRT')
            if op.mnemonic in ('b','ret'):
                break
    relative = auto.metadata(image)[2]
    slots = [0,0,0]
    if hook:
        # Resolve GOT-backed globals by their uses in the main-module lookup.
        pages, pointers, loads = {}, {}, {}
        for pc in range(user,user+512,4):
            i = code.get(pc)
            if not i:
                continue
            if i.mnemonic in ('adrp','adr','add','mov'):
                pages[operand(i,0)] = auto.literal(i,pages)
            elif i.mnemonic=='ldr' and i.operands[1].type==auto.MEM:
                dst = operand(i,0)
                off = auto.address(i,pages)
                source = auto.address(i,pointers)
                if source is not None:
                    loads[dst] = source
                    if i.operands[1].mem.disp==0x48:
                        slots[1] = source
                pointers[dst] = relative.get(off)
                pages.pop(dst,None)
            elif i.mnemonic in ('tbz','tbnz') and operand(i,1)==1:
                slots[0] = loads.get(operand(i,0),0)
            if all(slots[:2]):
                break
        require(all(data<=p<=len(image)-8 and p%8==0 for p in slots[:2])
                and slots[0]!=slots[1], 'unknown module lookup')
        struct.pack_into('<Q',image,slots[0],2)
        struct.pack_into('<Q',image,slots[1],MAIN)
        slots = [0,0,0]
        pool=find_pool(code,user)
        struct.pack_into('<I',image,pool,RET)
    else:
        # Direct-write CRT passes (alias, module base, extent) to its mapper.
        values, loads = {}, {}
        for pc in range(bootstrap,bootstrap+192,4):
            i = code[pc]
            if i.mnemonic=='cmp' and operand(i,1)==1:
                slots[0] = loads.get(operand(i,0),0)
            elif i.mnemonic=='ldr' and i.operands[1].type==auto.MEM:
                loads[operand(i,0)] = auto.address(i,values)
                if slots[0] and operand(i,0)=='x1':
                    slots[1:] = [loads['x1'],values.get('x0')]
                    break
            elif i.mnemonic in ('adr','adrp','add','mov'):
                values[operand(i,0)] = auto.literal(i,values)
        require(all(p and data<=p<=len(image)-16 and p%8==0 for p in slots)
                and len(set(slots))==3,'unknown direct-write CRT')
    require(bootstrap in code and bootstrap!=hook,'bad platform entry')
    struct.pack_into('<I',image,bootstrap,RET)
    for i in code.values():
        if i.mnemonic=='mrs' and i.op_str.endswith(', ctr_el0'):
            struct.pack_into('<I',image,i.address,0xd2800080 | (aot.word(image,i.address)&31))
        if i.mnemonic in ('dc','ic') and i.op_str.startswith(('civac,','ivau,')):
            struct.pack_into('<I',image,i.address,0xd503201f)
        if i.mnemonic=='svc':
            struct.pack_into('<I',image,i.address,0xd2800000 if operand(i,0)==0x27 else TRAP)
    fixes=auto.packed_relative(image,tags)
    require(all(data<=at<=len(image)-8 for at in fixes),'RELR outside writable data')
    imports = {b'_ZN2nn2oe17GetDisplayVersionEPNS0_14DisplayVersionE':0xffffffff,
               b'_ZN2nn4util8SNPrintfEPcmPKcz':0xfffffffe,
               **{name:0xfffffffd-j for j,name in enumerate(
                   (b'memset',b'memcpy',b'malloc',b'memcmp',b'strlen',b'memmove',
                    b'memchr',b'strcmp',b'strncmp',b'strchr',b'strrchr'))}}
    imports.update({name:0xffffffff-i for i,name in enumerate(link.EXTRA,13)})
    imports.update({name:0xffffffff-i for name,i in link.ALIASES.items()})
    bindings = {}
    extent=len(image)
    extended=bool(linker and linker.provider)
    for pos,sz in ((7,8),(23,2)):
        require(tags.get(sz,0)%24==0 and tags.get(sz,0)<=len(image),'invalid RELA')
        at = tags.get(pos,0)
        for p in range(at,at+tags.get(sz,0),24):
            dest,info,add = struct.unpack_from('<QQq',image,p)
            require(data<=dest<=extent-8 and dest%8==0,'bad relocation destination')
            kind = info & 0xffffffff
            if info==1027:
                value = add
            else:
                require(kind in (1025,1026,257),'unsupported relocation')
                sym = tags[6]+24*(info>>32)
                name,_,_,section,value,_ = struct.unpack_from('<IBBHQQ',image,sym)
                start = tags[5]+name
                symbol = bytes(image[start:start+256]).split(b'\0')[0]
                if section:
                    value += add
                elif symbol in imports and not add:
                    value = imports[symbol]
                    extended |= (0xffffffff-value in (4,) or 0xffffffff-value>=13)
                elif linker and symbol in linker.functions and not add and kind in (257,1025,1026):
                    value=linker.function(image,symbol,bindings)
                elif (linker and not add and (kind==1026 or image[sym+4]&15==2)
                      and linker.game_import(symbol)):
                    value=linker.game_function(image,symbol,bindings)
                elif symbol in (b'_ZN2nn2ro6detail15g_pAutoLoadListE',
                                b'_ZN2nn2ro6detail35g_LookupGlobalManualFunctionPointerE'):
                    # The two unused nn::ro loader globals are null in the service.
                    struct.pack_into('<Q',image,dest,0)
                    continue
                else:
                    require(linker and not add and kind in (257,1025) and info>>32 and
                            image[sym+4]&15 in (0,1),f'unavailable plugin import {symbol!r}')
                    value = linker.bind(image,symbol,bindings)
            require(dest not in fixes,'duplicate relocation destination')
            require(0<=value<=len(image) or value in imports.values(),'bad pointer')
            fixes[dest]=value
    require(len(fixes)<=8192,'too many plugin relocations')
    if not hook:
        struct.pack_into('<I',image,slots[0],3)
    if extended or bindings:
        require(linker is not None,'extended imports need a group context')
        linker.finish(image,bindings)
        text |= link.EXT
    if any(i.mnemonic in ('mrs','msr') and 'tpidr' in i.op_str for i in code.values()):
        text |= TP
    return (HEADER.pack(len(image),entry,hook,len(fixes),text|FULL,data,*slots[1:])+image+
            b''.join(struct.pack('<II',k,v) for k,v in fixes.items()))


def private_bss(payload,start,end):
    # Only unlinked jobs with a private zero-filled tail qualify.
    size,_,_,count,flags,rw,_,_=HEADER.unpack_from(payload)
    lo,hi=(start+7)&~7,end&~7
    if lo<rw or hi<=lo or hi>size or flags&link.ENV:
        return payload
    if flags&link.EXT and (hi>size-16 or aot.word(payload,32+size-12)):
        return payload
    if any(lo<=at<hi for at,_ in struct.iter_unpack('<II',payload[32+size:32+size+8*count])):
        return payload
    out=bytearray(payload)
    struct.pack_into('<I',out,16,flags|link.SCALARS)
    return bytes(out)+struct.pack('<II',lo,hi)


def stable_result(data,direct,payload=None):
    # Only scalar stores in main data may differ. Keep the changed byte mask,
    # original word, ordering, pointers, executable writes and state exact.
    out=bytearray(data)
    if payload and aot.word(payload,16)&link.SCALARS:
        lo,hi=struct.unpack_from('<II',payload,len(payload)-8)
        base=result_offset(data)-aot.word(payload,20)
        for off in range(lo+base,hi+base,8):
            value=struct.unpack_from('<Q',out,off)[0]
            if 0<value<=0xffffffff:
                struct.pack_into('<Q',out,off,1)
    if not direct:
        return bytes(out)
    for k in range(aot.word(data,0)):
        at=4+16*k
        site,value,tag,before=struct.unpack_from('<4I',data,at)
        if tag==4 and layout.current().ro<=site<=layout.current().size-4 and not site%4:
            mask=sum(1<<b for b in range(4) if ((value^before)>>(8*b))&255)
            struct.pack_into('<I',out,at+4,mask)
    return bytes(out)


def run(payload, runs=2, main=None):
    size,_,hook,_,text,rw,_,_ = HEADER.unpack_from(payload)
    extent = layout.current().size if text & FULL else layout.current().rw
    job = payload if hook and not text&link.ENV else payload+bytes(main[:extent])
    require(hook and not text&link.ENV or len(job)==len(payload)+extent,"missing main snapshot")
    with tempfile.TemporaryDirectory() as tmp:
        exe=Path(tmp)/'plugin-init'
        try:
            subprocess.run(['xcrun','clang','-arch','arm64','-O2','-DEXL_STANDALONE',
                            '-x','c',SERVICE,'-o',exe],check=True,timeout=45)
            first=None
            for _ in range(runs):
                p=subprocess.run([exe],input=job,stdout=subprocess.PIPE,timeout=6)
                require(p.returncode==0 and len(p.stdout)>=RESULT and len(p.stdout)==result_offset(p.stdout)+size+(link.HEAP if text & link.EXT else 65536)-rw,
                        f'plugin-init failed ({p.returncode})')
                if first is not None and p.stdout!=first and stable_result(first,not hook,payload)!=stable_result(p.stdout,not hook,payload):
                    diff=next((i for i,(a,b) in enumerate(zip(first,p.stdout)) if a!=b),min(len(first),len(p.stdout)))
                    raise ValueError(f'unstable plugin initialization at result+{diff:#x}')
                first=p.stdout
            return first
        except (OSError,subprocess.SubprocessError) as exc:
            raise ValueError(f'plugin service: {exc}') from exc


def decode_words(words, main, rw, code):
    """Validate captured AArch64 words. Rebase a complete ADRP/ADD/BR group only."""
    decoder = cs.Cs(cs.CS_ARCH_ARM64,0)
    decoder.detail = True
    decoded = {}
    for pc, word in words.items():
        if pc>=layout.current().ro:
            continue
        i = next(decoder.disasm(struct.pack('<I',word),pc),None)
        require(i and not {'x18','w18'} & {i.reg_name(r) for g in i.regs_access() for r in g},
                f'invalid or reserved-register patch at {pc:#x}')
        decoded[pc] = i
    writes = []
    far = {}
    for pc,i in sorted(decoded.items()):
        if i.mnemonic=='adr':
            require(0<=operand(i,1)<len(main),'ADR outside main')
        elif i.mnemonic=='adrp':
            add,br = decoded.get(pc+4),decoded.get(pc+8)
            reg = operand(i,0)
            if (add and add.mnemonic=='add' and operand(add,0)==operand(add,1)==reg
                    and add.operands[2].type==auto.IMM and 0<=operand(i,1)+operand(add,2)<len(main)
                    and not (br and br.mnemonic in ('br','blr'))):
                writes.append(dict(site=pc,before=aot.word(main,pc),word=words[pc],far=None))
                continue
            require(add and br and add.mnemonic=='add' and br.mnemonic in ('br','blr')
                    and operand(add,0)==operand(add,1)==operand(br,0)==reg
                    and add.operands[2].type==auto.IMM and operand(add,2)<4096
                    and all(j.reg_name(j.operands[0].reg).startswith('x') for j in (i,add,br)),
                    f'incomplete far branch at {pc:#x}')
            # Same relative layout as the 16 KiB aligned service mapping.
            module = ((layout.current().size+16383)&-16384) + (-rw&16383)
            cb = operand(i,1)+operand(add,2)-module
            require(cb in code,'far branch outside module')
            far[pc]=cb
        elif i.mnemonic in ('br','blr'):
            require(pc-8 in far,'unbound indirect jump')
        elif i.mnemonic in ('b','bl','cbz','cbnz','tbz','tbnz') or i.mnemonic.startswith('b.'):
            require(0<=operand(i,-1)<layout.current().text,'branch outside main')
        else:
            require(i.mnemonic in ('nop','mov','movk','add','sub','subs','adds','cmp','cmn',
                                    'tst','and','orr','eor','csel','cset','lsl','lsr','asr',
                                    'fmov','fmul','fadd','fsub','fcmp','ret','ldr','str',
                                    'ldrb','strb','ldrh','strh','ldp','stp','ldur','stur','ldrsw',
                                    'ldursw','ldrsb','ldrsh','ldarb','ldar','stlr','stlrb','ldaxr','stlxr',
                                    'mul','madd','msub','smull','umull','udiv','sdiv','neg','negs','mvn',
                                    'movn','movz','ror','extr','sxtw','sxth','sxtb','uxth','uxtb','ubfx',
                                    'sbfx','bfi','bfxil','ubfiz','rev','rev16','clz','rbit','bic','bics',
                                    'eon','orn','ands','ccmp','ccmn','cinc','csetm','csinc','csinv','csneg',
                                    'fdiv','fmadd','fmsub','fabs','fneg','fsqrt','fmin','fmax','fcsel',
                                    'fcvt','fcvtzs','fcvtzu','ucvtf','scvtf','fcmpe','movi','dup','ins')
                    and (i.mnemonic not in ('ldr','ldrsw') or i.operands[1].type==auto.MEM),
                    f'unsupported instruction write {i.mnemonic} at {pc:#x}')
        writes.append(dict(site=pc, before=aot.word(main,pc), word=words[pc], far=far.get(pc)))
    for pc,word in words.items():
        if pc>=layout.current().ro:
            writes.append(dict(site=pc,before=aot.word(main,pc),word=word,far=None,data=True))
    return writes


def discover(image, code, init, refs, constructors, runs, text, rw, main, linker=None, bss=None):
    try:
        payload = packet(image, code, init, refs, constructors, text, rw, linker)
    except (KeyError, StopIteration, struct.error, IndexError) as exc:
        raise ValueError('unsupported exlaunch service ABI') from exc
    if linker:
        payload=linker.environment(payload)
    if bss and (not linker or not linker.provider):
        payload=private_bss(payload,bss,len(image))
    data = run(payload, runs, main)
    count = aot.word(data, 0)
    require((count or aot.word(payload,16)&link.EXT) and count <= layout.current().size//4 and result_offset(data)<=len(data), 'bad service hook count')
    records, words, jumps, external = [], {}, [], []
    peer_updates=[]
    for i in range(count):
        site, cb, fp, pc = struct.unpack_from('<4I', data, 4+16*i)
        if fp==8:
            require(linker and site>>24 in linker.peers,'unknown provider')
            peer_updates.append(i)
            continue
        require(site%4==0 and site<layout.current().size, 'invalid write address')
        if fp==7:
            owner,mask=pc&255,pc>>8
            require(linker and 0<mask<=15,'bad module write')
            target,text_end=linker.target(owner,main)
            require(site+4<=len(target),f'module {owner} write outside image at {site:#x}')
            if site<text_end:
                require(mask==15,'partial instruction overwrite')
                decode_words({site:cb},target,rw,code)
            external.append(dict(owner=owner,site=site,mask=mask,word=cb,
                                 before=aot.word(target,site),index=i))
            continue
        if not refs and fp in (4,5,6):
            require(layout.current().ro<=site and pc==aot.word(main,site),'invalid data edit')
            words[site]=cb
            continue
        require(site<layout.current().text,'invalid text address')
        if refs:
            require(pc in code and fp in (0,1), 'invalid inline registration')
        else:
            require(fp in (0,2,3) and pc==aot.word(main,site),'changed direct site')
            if fp==2:
                require(site not in words,'duplicate word')
                words[site]=cb
                continue
            if fp==3:
                jumps.append(site)
        require(cb in code, 'invalid callback')
        records.append((pc, site, cb, bool(fp) if refs else False))
    writes = decode_words(words,main,rw,code) if words else []
    require(len({r[1] for r in records}|set(words))+len(external)+len(peer_updates)==count,'duplicate service record')
    state = data[result_offset(data):]
    helpers = {}
    for off in range(0,len(state),8):
        ptr, = struct.unpack_from('<Q',state,off)
        if MAIN < ptr < MAIN+layout.current().text:
            helpers[rw+off] = ptr-MAIN
    report = dict(writes=writes, jumps=jumps, data=rw, size=len(image), mode="inline" if refs else "call", constructors=[hex(v) for v in constructors], entry=hex(init),
                  input_sha256=hashlib.sha256(payload).hexdigest(),
                  result_sha256=hashlib.sha256(stable_result(data,not refs,payload)).hexdigest(),
                  state_words={hex(rw+j):hex(aot.word(state,j))
                               for j in range(0,len(state),4) if aot.word(state,j)})
    if aot.word(payload,16)&link.SCALARS:
        report['private_bss']=list(struct.unpack_from('<II',payload,len(payload)-8))
    if peer_updates:
        report["peer_updates"]=peer_updates
    if external:
        touched={(12,s) for s in [r[1] for r in records]+list(words)}
        masks={}
        for w in external:
            key=w['owner'],w['site']
            require(key not in touched and not masks.get(key,0)&w['mask'],'overlapping module edits')
            masks[key]=masks.get(key,0)|w['mask']
        report['module_writes']=external
    return records, helpers, report, payload, data


def embed(patch, patch_off, plan, image):
    payload, result = plan['service']
    start = patch_off+len(patch)
    patch.extend(payload)
    patch.extend(result)
    rw = aot.word(payload,20)
    module = ((patch_off+len(patch)+rw+aot.PAGE-1)&-aot.PAGE)-rw
    patch.extend(bytes(module-patch_off-len(patch)))
    patch.extend(image[:rw])
    patch.extend(bytes(len(result)-result_offset(result)))
    text=aot.word(payload,16)
    if text & TP:
        count=sum(1 for (op,) in struct.iter_unpack('<I',image[:text & link.TEXT_MASK])
                  if op & ~31 in (0xd53bd040,0xd53bd060,0xd51bd040))
        patch.extend(bytes(-(patch_off+len(patch))%aot.PAGE))
        patch.extend(bytes((count*20+aot.PAGE-1)&-aot.PAGE))
    return start, len(payload), module


def sites(plan):
    return [h[0] for h in plan['hooks']] + [w['site'] for w in plan.get('writes',())]


def validate_group(items):
    require(policy.resolve(items,{}) is None,'unresolved hook conflict')


@layout.scoped
def identify_group(paths,build,main,folder=None,excluded=None):
    by_name={p.name:p for p in paths}
    cfg,digest=policy.load(paths[0].parent)
    priority=cfg.get('priority',{})
    policy.order(by_name,cfg)
    implicit=link.dependencies(by_name,cfg)
    order=policy.order(by_name,cfg,implicit)
    groups={n:g for g in policy.components(order,cfg,implicit) for n in g}
    removed=dict(excluded or {})
    while True:
        linker=link.Linker(folder)
        linker.cfg=cfg
        plugins,plans,rejected=[],[],[]
        active=set()
        for name in order:
            path=by_name[name]
            raw=path.read_bytes()
            try:
                if name in removed:
                    raise ValueError(removed[name])
                group=groups[name]
                if len(group)>1 and group[0]==name:
                    linker.declare(group,by_name)
                missing=(implicit[name]|set(cfg.get('requires',{}).get(name,[])))-active-set(group)
                require(not missing,f'unavailable providers {sorted(missing)}')
                linker.begin(name,raw)
                plugin,plan=auto.identify(path,build,main,linker=linker)
                policy.configure(plan,cfg)
                linker.commit(raw,plan)
            except (ValueError,link.ModError,struct.error) as exc:
                if len(paths)==1:
                    raise ValueError(str(exc)) from exc
                rejected.append(dict(slot=name,sha256=hashlib.sha256(raw).hexdigest(),reason=str(exc)))
                continue
            active.add(name)
            plugin['sites']=sites(plan)
            plugin['hooks']=[h[0] for h in plan['hooks']]
            plugin['protected_sites']=sorted(set(plugin['sites'])|{a for a,_ in plan['checks']}|
                {w['site'] for w in plan.get('module_writes',()) if w['owner']==12})
            plugin['priority']=priority.get(name,0)
            plugins.append(plugin)
            plans.append((name,plan))
        incomplete={n for n in active if not set(groups[n])<=active}
        if incomplete:
            for n in incomplete:
                removed[n]='incomplete dependency cycle'
            continue
        require(plugins,f'no supported plugins: {rejected}')
        conflict=policy.resolve(plans,priority)
        if not conflict:
            break
        loser,reason=conflict
        removed[loser]=reason
    validate_group(plans)
    edits={site for _,plan in plans for site in sites(plan) if site<layout.current().text}
    functions={hex(addr):members for addr,members in aot.function_groups(main,edits).items()}
    return dict(plugins=plugins,rejected=rejected,functions=functions,order=[p['slot'] for p in plugins],
                chains={hex(k):v for k,v in policy.chains(plans).items()},policy_sha256=digest,sites=[s for p in plugins for s in p['sites']]), dict(
        checks=[c for _,p in plans for c in p['checks']])


@layout.scoped
def compile_group(main,patch,patch_off,build,args,folder=None):
    linker=link.Linker(folder)
    require(len(args)%3==0 and 3<=len(args)<=27,'invalid plugin list')
    linker.cfg,_=policy.load(Path(args[0]).parent)
    modules=[]
    paths={Path(p).name:Path(p) for p in args[::3]}
    deps=link.dependencies(paths,linker.cfg)
    cycles={g[0]:g for g in policy.components(paths,linker.cfg,deps) if len(g)>1}
    for i in range(0,len(args),3):
        path,digest,expected=args[i:i+3]
        raw=Path(path).read_bytes()
        require(hashlib.sha256(raw).hexdigest()==digest,'changed plugin')
        if Path(path).name in cycles:
            linker.declare(cycles[Path(path).name],paths)
        linker.begin(Path(path).name,raw)
        recipe,plan,image=auto.analyze(raw,build,main,runs=1,linker=linker)
        policy.configure(plan,linker.cfg)
        linker.commit(raw,plan)
        require(auto.fingerprint(recipe)==expected,'changed plugin registrations')
        modules.append((Path(path).name,plan,image))
    validate_group([(s,p) for s,p,_ in modules])
    aot.emit(main,patch,patch_off,None,dict(group=modules,checks=[]))
