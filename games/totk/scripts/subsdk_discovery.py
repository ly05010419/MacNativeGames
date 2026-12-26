"""Validate and compile callbacks discovered by native initialization."""
import subsdk_layout as layout
import hashlib
import json
import struct
from pathlib import Path

import capstone as cs
from capstone.arm64 import ARM64_OP_REG as REG, ARM64_OP_IMM as IMM, ARM64_OP_MEM as MEM
import subsdk_emit as aot

VERSIONS = {build:b'1.4.3' for build in layout.VERSIONS}
INLINE = {b'exl_inline_hook_impl', b'exl_inline_float_hook_impl'}


def require(ok, message):
    if not ok:
        raise ValueError('subsdk runtime: ' + message)


def reg(ins, num):
    return (ins.reg_name(num) or '').replace('w', 'x', 1)


def operand(ins, index):
    op = ins.operands[index]
    if op.type == REG:
        return reg(ins, op.reg)
    if op.type == IMM:
        return op.imm << op.shift.value


def packed_relative(image,tags):
    """ELF64 DT_RELR addresses alternate between absolute slots and bitmaps."""
    if not tags.get(35):
        return {}
    require(36 in tags and tags.get(37,8)==8 and tags[35]%8==0 and
            tags[36]%8==0 and tags[36]+tags[35]<=len(image),'invalid RELR table')
    result={}
    cursor=None
    for pos in range(tags[36],tags[36]+tags[35],8):
        word=struct.unpack_from('<Q',image,pos)[0]
        if word&1:
            require(cursor is not None,'RELR bitmap without base')
            slots=[cursor+i*8 for i in range(63) if word&(2<<i)]
            cursor+=504
        else:
            require(word%8==0,'unaligned RELR slot')
            slots=[word]
            cursor=word+8
        for slot in slots:
            require(slot<=len(image)-8 and slot not in result and len(result)<8192,'bad RELR slot')
            value=struct.unpack_from('<Q',image,slot)[0]
            require(value<=len(image),'invalid RELR addend')
            result[slot]=value
    return result


def metadata(image):
    """MOD0 dynamic tags and exlaunch GOT references, independent of NSO header dynsym hints."""
    mod = aot.word(image, 4)
    require(image[mod:mod+4] == b'MOD0', 'missing MOD0')
    dyn = mod + struct.unpack_from('<i', image, mod+4)[0]
    require(0 <= dyn < len(image), 'bad dynamic table')
    tags = {}
    for at in range(dyn, dyn+4096, 16):
        typ, value = struct.unpack_from('<QQ', image, at)
        if not typ:
            break
        tags[typ] = value
    else:
        raise ValueError('unterminated dynamic table')
    if tags.get(35) and 7 not in tags and 8 not in tags:
        tags.update({7:0,8:0})
    require({5, 6, 7, 8} <= tags.keys() and tags[8] <= len(image) and tags[8] % 24 == 0,
            'expected DT_INIT and RELA')
    refs, relative = {}, packed_relative(image,tags)
    tables=[(tags[7],tags[8])]
    if tags.get(2):
        require(23 in tags and tags.get(20,7)==7,'invalid PLT relocations')
        tables.append((tags[23],tags[2]))
    for begin,length in tables:
        require(length%24==0 and begin+length<=len(image),'bad RELA bounds')
        for at in range(begin,begin+length,24):
            dest,info,addend=struct.unpack_from('<QQq',image,at)
            if info==1027:
                relative[dest]=addend
            kind=info&0xffffffff
            if kind==1025 or kind in (257,1026):
                sym=tags[6]+24*(info>>32)
                name=tags[5]+aot.word(image,sym)
                symbol=bytes(image[name:name+128]).split(b'\0')[0]
                if symbol in INLINE:
                    refs[dest]=symbol
                if struct.unpack_from('<H',image,sym+6)[0]:
                    relative[dest]=struct.unpack_from('<Q',image,sym+8)[0]+addend
    size = tags.get(27, 0)  # DT_INIT_ARRAYSZ
    require(size % 8 == 0 and size <= 4096 and (not size or 25 in tags), 'bad constructor array')
    constructors = [relative.get(tags[25]+i) for i in range(0, size, 8)]
    if tags.get(33):
        require(32 in tags and 0<tags[33]<=4096 and tags[33]%8==0,'bad preinit array')
        constructors=[relative.get(tags[32]+i) for i in range(0,tags[33],8)]+constructors
    if not tags.get(12):
        # Only a single, relocated CRT entry is unambiguous here. A list of
        # unrelated constructors is not an alternative user entry point.
        require(len(constructors)==1 and constructors[0] and not tags.get(33),
                'missing DT_INIT or unique CRT constructor')
        return constructors[0],refs,relative,[]
    return tags[12], refs, relative, constructors


def literal(ins, values):
    """Propagate a page, address, immediate or register copy."""
    m = ins.mnemonic
    if m in ('adrp', 'adr'):
        return operand(ins, 1)
    if m == 'mov':
        src = operand(ins, 1)
        return src if isinstance(src, int) else values.get(src)
    if m == 'add' and ins.operands[2].type == IMM:
        base = values.get(operand(ins, 1))
        if isinstance(base, int):
            return base + operand(ins, 2)


def address(ins, values):
    mem = ins.operands[1].mem
    base = values.get(reg(ins, mem.base))
    if isinstance(base, int) and not mem.index:
        return base + mem.disp


def installer(code, start, refs):
    values, found = {}, set()
    for pc in range(start, start+512, 4):
        ins = code.get(pc)
        if not ins or ins.mnemonic == 'ret':
            break
        if ins.mnemonic in ('ldr','ldur') and ins.operands[1].type == MEM:
            found.add(refs.get(address(ins, values)))
        value=literal(ins,values)
        for r in ins.regs_access()[1]:
            values.pop(reg(ins,r),None)
        if isinstance(value,int):
            values[operand(ins,0)]=value
    return bool(refs) and set(refs.values()) <= found


def local_veneer(code,pc):
    """Return a static target and the start of a local ADR[P] tail thunk."""
    branch=code[pc]
    if branch.mnemonic not in ('br','blr') or operand(branch,0) not in ('x16','x17'):
        return None
    dst=operand(branch,0)
    start=pc-4
    inst=code.get(start)
    add=0
    if inst and inst.mnemonic=='add' and operand(inst,0)==operand(inst,1)==dst:
        add=operand(inst,2)
        if not isinstance(add,int):
            return None
        start-=4
        inst=code.get(start)
    if inst and inst.mnemonic in ('adr','adrp') and operand(inst,0)==dst:
        target=operand(inst,1)+add
        require(target in code and target%4==0,'invalid local thunk')
        return start,target
    return None


def validate_calls(code, entries, state, rw, imports=None):
    """Allow resolved GOT imports and main calls proven on all incoming paths."""
    imports = imports or {}
    from subsdk_runtime import MAIN
    pending = [(pc,{}) for pc in entries]
    incoming = {}
    while pending:
        pc, values = pending.pop()
        if pc in incoming:
            old = incoming[pc]
            values = {k:v for k,v in old.items() if values.get(k)==v}
            if values == old:
                continue
        incoming[pc] = values
        i = code[pc]
        m = i.mnemonic
        if m=='ret':
            continue
        out = values.copy()
        for r in i.regs_access()[1]:
            out.pop(reg(i,r),None)
        thunk=local_veneer(code,pc)
        if thunk:
            _,target=thunk
            require(values.get(operand(i,0))==target,'ambiguous local thunk')
            pending.append((target,{}))
            if m=='br':
                continue
        elif m=='br':
            require(values.get(operand(i,0)) in imports.values(),'unresolved import branch')
            continue
        if m in ('bl','blr'):
            if m=='blr' and not thunk:
                target = values.get(operand(i,0),0)
                require(target in imports.values() or MAIN<=target<MAIN+layout.current().text and not target%4,
                        f'unresolved main call at {pc:#x}')
            elif m=='bl':
                pending.append((operand(i,0),{}))
            out = {k:v for k,v in out.items() if k in {f'x{j}' for j in range(19,30)}}
        elif m in ('adrp','adr','mov','movk','add','ldr'):
            dst = operand(i,0)
            value = literal(i,values)
            if m=='ldr' and i.operands[1].type==MEM and i.reg_name(i.operands[0].reg).startswith('x'):
                slot = address(i,values)
                if slot is not None and rw<=slot<=rw+len(state)-8:
                    ptr = struct.unpack_from('<Q',state,slot-rw)[0]
                    if ptr==MAIN or imports.get(slot)==ptr:
                        value = ptr
            if m=='movk' and dst in values:
                value = (values[dst] & ~(0xffff<<i.operands[1].shift.value)) | operand(i,1)
            if m=='add' and i.operands[2].type==REG and not i.operands[2].shift.value:
                left,right = (values.get(operand(i,k)) for k in (1,2))
                if left is not None and right is not None:
                    value = left+right
            if value is not None:
                out[dst] = value & (0xffffffff if i.reg_name(i.operands[0].reg).startswith('w')
                                    else 0xffffffffffffffff)
        if m in ('b','cbz','cbnz','tbz','tbnz') or m.startswith('b.'):
            pending.append((operand(i,-1),out))
            if m=='b':
                continue
        pending.append((pc+4,out))


def closure(code, entries, image, ro, data, helpers, direct=False, imports=None):
    """Follow both sides of branches and local calls; keep only reachable code."""
    pending, seen, const, bound = list(entries), set(), [], set()
    allowed = set(('add sub and bics bti ccmp clz cmp csel cset eor fcmpe fcmp fmov fadd fsub fmul '
                   'ldp ldr ldrb ldrh ldrsw lsl lsr mov movk neg nop orr rev stp str strb strh tst '
                   'adrp ret blr bl b cbnz cbz tbz tbnz').split())
    allowed.update(('bfi bfxil ubfiz sbfiz sbfx extr uxtb uxth sxth sxtb rev16 rbit '
                    'udiv sdiv msub smull umull umulh cinc cinv cneg csetm csinc csinv csneg '
                    'cmn ccmn orn eon bic mvn negs ror ldurh ldurb ldrsb ldrsh sturb sturh '
                    'ldar stlr ldaxr stlxr ldarb stlrb fdiv fneg fabs fsqrt fmin fmax fcvt '
                    'fcvtzs fcvtzu scvtf ucvtf fmadd fmsub fcsel dup ins movi').split())
    allowed.update(('adr','ldur','stur','adds','subs','asr','sxtw','ubfx','mul','madd'))
    if direct:
        allowed.update("bic cinc ldur ldurh movi msub stur subs ubfiz umulh".split())
    branch_targets=set(entries)
    thunk_interiors=set()
    while pending:
        pc = pending.pop()
        if pc in seen:
            continue
        require(pc in code and 0 <= pc < ro, f'callback escaped text at {pc:#x}')
        seen.add(pc)
        i = code[pc]
        m = i.mnemonic
        thunk=local_veneer(code,pc)
        if thunk:
            start,target=thunk
            require(all(pos in seen for pos in range(start,pc,4)),'truncated local thunk')
            thunk_interiors.update(range(start+4,pc+4,4))
            branch_targets.add(target)
            pending.append(target)
            if m=='blr':
                pending.append(pc+4)
            continue
        if m=='br':
            # Standard PLT stubs and compact ADR[P]/LDR/BR veneers.
            add=code.get(pc-4)
            compact=add and add.mnemonic=='ldr'
            start=pc-(8 if compact else 12)
            page,ld=code.get(start),code.get(start+4)
            require(imports and page and ld and add and page.mnemonic in ('adrp','adr')
                    and operand(page,0)=='x16' and ld.mnemonic=='ldr'
                    and operand(ld,0)==operand(i,0)=='x17' and ld.operands[1].type==MEM
                    and address(ld,{'x16':operand(page,1)}) in imports
                    and (compact or add.mnemonic=='add' and operand(add,0)==operand(add,1)=='x16')
                    and all(pos in seen for pos in range(start,pc,4)),
                    'unsupported indirect branch')
            continue
        thread_op = m in ('mrs','msr') and (aot.word(image,pc)&~31) in (
            0xd53bd040,0xd53bd060,0xd51bd040)
        require(thread_op or m in allowed or m.startswith('b.'), f'unhandled callback instruction {pc:#x} {m}')
        require(not {'x18', 'w18'} & {i.reg_name(x) for group in i.regs_access() for x in group},
                'callback uses reserved x18')
        if m == 'ret':
            require(not i.operands, 'nonstandard return')
            continue
        if m in ('b', 'bl', 'cbnz', 'cbz', 'tbz', 'tbnz') or m.startswith('b.'):
            branch_targets.add(operand(i,-1))
            pending.append(operand(i, -1))
            if m == 'b':
                continue
        if m in ('ldr','ldrsw') and i.operands[1].type!=MEM:
            width=8 if i.reg_name(i.operands[0].reg).startswith(('x','d')) and m=='ldr' else 4
            require(i.reg_name(i.operands[0].reg)[0] in 'xwsd' and
                    0<=operand(i,1)<=len(image)-width,'literal pool load')
        if m in ('adrp','adr'):
            require(0<=operand(i,1)<len(image),'address outside module')
        if m == 'blr' and not direct:
            # Only indirect calls proved to use a resolved game helper slot.
            callee = operand(i, 0)
            for q in range(pc-4, pc-48, -4):
                ld = code.get(q)
                if not ld or ld.mnemonic in ('b', 'ret', 'bl', 'blr'):
                    raise ValueError('unresolved indirect call')
                if callee in [reg(ld, w) for w in ld.regs_access()[1]]:
                    break
            require(ld.mnemonic == 'ldr' and ld.operands[1].type == MEM, 'indirect target source')
            base = reg(ld, ld.operands[1].mem.base)
            for j in range(q-4, q-64, -4):
                page = code.get(j)
                if not page or page.mnemonic in ('b', 'ret', 'bl', 'blr'):
                    raise ValueError('unresolved helper slot')
                if base in [reg(page, w) for w in page.regs_access()[1]]:
                    break
            require(page.mnemonic == 'adrp', 'unresolved helper page')
            slot = address(ld, {base: operand(page, 1)})
            require(slot in helpers or imports and slot in imports, 'indirect call outside helper set')
            if slot in helpers:
                bound.add(slot)
        pending.append(pc+4)
    require(not branch_targets.intersection(thunk_interiors),'branch into local thunk')
    require(bound == helpers.keys(), 'unused initializer binding')
    spans = []
    for lo, hi in sorted([(pc,pc+4) for pc in seen]+const):
        if spans and (lo <= spans[-1][1] or
                      (lo-spans[-1][1] <= 16 and all(aot.word(image, pos) in (0, 0xd503201f)
                       for pos in range(spans[-1][1], lo, 4)))):
            spans[-1][1] = max(spans[-1][1], hi)
        else:
            spans.append([lo,hi])
    require(spans and spans[-1][1] <= ro, 'callback outside AOT island')
    return spans


def fingerprint(value):
    service=value.get('service',{})
    if service.get('private_bss'):
        # Keep the live words in the report. The canonical digest binds their shape.
        service=dict(service,state_words={})
        value=dict(value,service=service)
    if service.get('mode')=='call':
        # The stable result digest already covers pointer values and masks.
        writes=[dict(w,word=0) if w.get('data') else w for w in service['writes']]
        value=dict(value,service=dict(service,writes=writes))
    return hashlib.sha256(json.dumps(value, sort_keys=True).encode()).hexdigest()


@layout.scoped
def analyze(raw, build, main, *, runs=2, linker=None):
    from mod_exefs import Nso
    build = build[:32].lower()
    require(build in VERSIONS, 'unsupported game build')
    require(256 <= len(raw) <= 8*1024*1024, 'invalid NSO size')
    digest = hashlib.sha256(raw).hexdigest()
    declared = linker.cfg.get('targets',{}).get(digest) if linker else None
    require(declared is None or declared == build,'plugin targets another game build')
    for off in (16, 32, 48):
        addr, size = struct.unpack_from('<II', raw, off+4)
        require(addr+size <= 0x200000, 'segment too large')
    require(aot.word(raw, 60) <= 0x200000, 'BSS too large')
    nso = Nso(raw, 'subsdk')
    image = nso.image()
    text, ro, data = nso.segments
    require(text.address == 0 and text.size <= ro.address and ro.address+ro.size <= data.address,
            'bad segment layout')
    cs64 = cs.Cs(cs.CS_ARCH_ARM64, 0)
    cs64.detail = True
    cs64.skipdata = True
    code = {i.address:i for i in cs64.disasm(bytes(image[:text.size]), 0) if i.id}
    try:
        init, refs, relative, constructors = metadata(image)
        from subsdk_runtime import discover, result_offset
        records, helpers, report, payload, result = discover(image, code, init, refs, constructors, runs, text.size, data.address, main, linker, data.address+data.size)
        slots = {}
        entries = [r[2] for r in records]
        imports = {}
        from subsdk_link import EXTRA, EXT, BIND, FUNCTION, FOOTER, PEER, GAME_FUNCTION
        functions={}
        size=aot.word(payload,0)
        if aot.word(payload,16)&EXT:
            count=FOOTER.unpack_from(payload,32+size-16)[1]
            for k in range(count):
                owner,off,shadow,n=BIND.unpack_from(payload,32+size-32-16*k)
                if owner==GAME_FUNCTION:
                    functions[shadow]=0x7200000000+shadow
                    report.setdefault('game_imports',[]).append(payload[32+off:32+off+256].split(b'\0')[0].decode())
                elif owner&FUNCTION:
                    functions[shadow]=PEER+((owner&255)<<24)+off
        state = result[result_offset(result):]
        for at,value in struct.iter_unpack('<II',payload[32+size:32+size+8*aot.word(payload,12)]):
            idx = 0xffffffff-value
            if value in functions:
                # Before a cyclic provider initializes, the exact binding
                # shadow is the only valid alternative to its peer token.
                ptr=struct.unpack_from('<Q',state,at-data.address)[0]
                if ptr in (functions[value],0x7200000000+value):
                    imports[at]=ptr
            if idx<13+len(EXTRA) and struct.unpack_from('<Q',state,at-data.address)[0]==0x7300000000+idx:
                imports[at] = 0x7300000000+idx
        entries.extend(w['far'] for w in report['writes'] if w['far'] is not None)
        spans = closure(code, entries, image, ro.address, data.address, helpers, not refs, imports) if entries else []
        if not refs:
            validate_calls(code,entries,state,data.address,imports)
    except (struct.error, IndexError, KeyError, OverflowError) as exc:
        raise ValueError('malformed inline metadata') from exc

    def target(addr, replay=False):
        require(0 <= addr < min(layout.current().text, len(main)-3) and not addr % 4, 'bad game target')
        orig = aot.word(main, addr)
        if replay:
            i = next(cs64.disasm(bytes(main[addr:addr+4]), addr))
            if i.mnemonic in ('ldr','ldrsw') and i.operands[1].type==IMM:
                width=8 if orig>>24==0x58 else 4
                require(orig>>24 in (0x18,0x58,0x98) and orig&31 not in (18,31)
                        and 0<=operand(i,1)<=len(main)-width,'unsafe literal replay')
                return dict(offset=f'{addr:x}',word=f'{orig:08x}')
            require(i.id and (i.mnemonic in ('bl','b','cbz','cbnz','tbz','tbnz','adr','adrp',
                    'mov','fmul','fmov','str','ldr','add','sub','nop','cmp','tst','ldp','stp',
                    'and','orr','eor','csel','fadd','fsub','fcmp','ldrb','strb','ldrh','strh')
                    or i.mnemonic.startswith('b.'))
                    and not {'x18','w18'} & {i.reg_name(r) for g in i.regs_access() for r in g}
                    and (i.mnemonic != 'ldr' or i.operands[1].type == MEM),
                    f'cannot replay {addr:#x}')
        return dict(offset=f'{addr:x}', word=f'{orig:08x}')

    require(len({r[1] for r in records}) == len(records), 'duplicate game site')
    require(len({r[2] for r in records}) == len({r[2:] for r in records}), 'inconsistent callback ABI')
    recipe = dict(name='exlaunch-runtime', main=build, sha256=hashlib.sha256(raw).hexdigest(),
                  ranges=[[f'{a:x}', f'{b:x}'] for a,b in spans],
                  constants={f'{k:x}':v for k,v in slots.items()},
                  helpers=[dict(**target(v), slot=f'{k:x}') for k,v in sorted(helpers.items(),reverse=True)],
                  hooks=[dict(**target(addr, bool(refs)), callback=f'{cb:x}', fp=fp, call=f'{pc:x}')
                         for pc, addr, cb, fp in records], service=report)
    plan = aot.resolve(recipe, image)
    plan['service'] = payload, result
    plan['jumps'] = set(report['jumps'])
    plan['writes'] = report['writes']
    plan['peer_updates']=report.get('peer_updates',[])
    plan['module_writes']=report.get('module_writes',[])
    plan['checks'].extend((w['site'],w['before']) for w in plan['module_writes'] if w['owner']==12)
    plan['checks'].extend((w['site'],w['before']) for w in report['writes'])
    plan['pointers'].clear()  # the loader rebases these once, before game startup
    return recipe, plan, image


def identify(path, build, main, *, linker=None):
    recipe, plan, _ = analyze(path.read_bytes(), build, main, linker=linker)
    plugin = dict(slot=path.name, sha256=recipe['sha256'], profile=fingerprint(recipe),
                  compiler=hashlib.sha256(Path(aot.__file__).read_bytes()+Path(__file__).read_bytes()).hexdigest(),
                  discovery=recipe)
    import subsdk_runtime as runtime
    plugin['compiler'] = hashlib.sha256(bytes.fromhex(plugin['compiler'])+
        Path(runtime.__file__).read_bytes()+runtime.SERVICE.read_bytes()+
        runtime.link.SDK_FILE.read_bytes()+Path(runtime.link.__file__).read_bytes()+Path(runtime.policy.__file__).read_bytes()+runtime.SERVICE.with_name('subsdk_imports.h').read_bytes()+
        runtime.SERVICE.with_name('subsdk_peers.h').read_bytes()+
        Path(layout.__file__).read_bytes()+(layout.ROOT/'subsdk_layout.h').read_bytes()).hexdigest()
    return plugin, plan
