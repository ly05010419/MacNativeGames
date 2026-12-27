"""Emit wrappers for verified native callback registrations."""
import subsdk_layout as layout
import bisect
import hashlib
import json
import struct
from pathlib import Path

V143 = layout.SW1.build
PAGE = 0x4000


def word(data, off):
    return struct.unpack_from('<I', data, off)[0]


def resolve(recipe, image):
    """Validate the offsets captured by the initialization service."""
    ranges = [(int(a, 16), int(b, 16)) for a, b in recipe['ranges']]
    plan = dict(name=recipe['name'], ranges=ranges, checks=[], hooks=[], float=set(),
                pointers={}, constants={int(k, 16): v for k, v in recipe.get('constants', {}).items()})

    def site(item):
        addr = int(item['offset'], 16)
        if addr & 3 or addr >= layout.current().text:
            raise ValueError('target outside main text')
        plan['checks'].append((addr, int(item['word'], 16)))
        return addr

    for item in recipe.get('helpers', []):
        plan['pointers'][int(item['slot'], 16)] = site(item)
    for item in recipe['hooks']:
        cb = int(item['callback'], 16)
        if cb & 3 or not any(a <= cb and cb+4 <= b for a, b in ranges):
            raise ValueError('callback outside copied code')
        if item.get('fp'):
            plan['float'].add(cb)
        plan['hooks'].append((site(item), cb, int(item['word'], 16)))
    service = recipe.get('service')
    low, high = (service['data'],len(image)) if service else (0x13000,0x13800)
    plan['direct'] = bool(service and service['mode']=='call')
    for slots, size in [(plan['pointers'], 8), (plan['constants'], 4)]:
        for slot in slots:
            if slot % size or not low <= slot <= high-size:
                raise ValueError('state outside reserved writable area')
    return plan


def branch(pc, dest, link=False):
    delta = dest - pc
    if delta % 4 or not -(1 << 27) <= delta < (1 << 27):
        raise ValueError('unaligned or out-of-range inline branch')
    return (0x94000000 if link else 0x14000000) | ((delta >> 2) & 0x3ffffff)


def wrapper(pc, site, original, callback, pointers, constants, counter, chain=None):
    """Save Q0..31 then X0..30 in exlaunch FloatInlineCtx order.
    Standard InlineCtx starts at the GPR block. Keep Apple's x18 untouched.
    Callback edits survive the restore, including an edited S0.
    """
    code = []

    def here():
        return pc + 4*len(code)

    def address(reg, target):
        pages = (target >> 12) - (here() >> 12)
        if not -(1 << 20) <= pages < 1 << 20:
            raise ValueError('ADRP out of range')
        code.append(0x90000000 | (pages & 3) << 29 | ((pages >> 2) & 0x7ffff) << 5 | reg)
        code.append(0x91000000 | (target & 4095) << 10 | reg << 5 | reg)

    def vectors(load):
        for i in range(0, 32, 2):
            code.append((0xad400000 if load else 0xad000000) | i << 15 |
                        (i+1) << 10 | 31 << 5 | i)


    def gprs(load):
        for i in range(0, 32, 2):
            code.append((0xa9400000 if load else 0xa9000000) | i << 15 |
                        (i+1) << 10 | 31 << 5 | (31 if i == 18 else i))

    code.append(0xd10443ff)  # sub sp, sp, #272
    gprs(False)
    code.extend([0xd53b4209, 0xd53b440a, 0xd53b442b,  # NZCV, FPCR, FPSR
                 0xb90103e9, 0xb90107ea, 0xb9010beb, 0xd10803ff])
    vectors(False)
    for slot, dest in pointers.items():
        address(9, slot)
        address(10, dest)
        code.append(0xf900012a)
    for slot, val in constants.items():
        if not 0 <= val <= 0xffffffff:
            raise ValueError('constant outside 32-bit range')
        address(9, slot)
        code.append(0x5280000a | (val & 0xffff) << 5)
        if val >> 16:
            code.append(0x72a0000a | (val >> 16) << 5)  # movk w10, high, lsl #16
        code.append(0xb900012a)
    # All callbacks see one saved context. Only the final restore replays main.
    for target,fp,count_at,disable_at in chain or [(*callback,counter,None)]:
        if disable_at is not None:
            address(9,disable_at)
            code.append(0xb940012a)
            skip=len(code)
            code.append(0)
        code.append(0x910003e0 if fp else 0x910803e0)
        code.append(branch(here(),target,True))
        address(9,count_at)
        code.extend([0xb940012a,0x1100054a,0xb900012a])
        if disable_at is not None:
            code[skip]=0x3500000a | ((len(code)-skip)<<5)  # cbnz w10, next
    vectors(True)
    code.extend([0x910803ff, 0xb94103e9, 0xb94107ea, 0xb9410beb,
                 0xd51b4209, 0xd51b440a, 0xd51b442b])
    gprs(True)
    code.append(0x910443ff)
    # Relocate the displaced instruction without clobbering a scratch register.
    if original & 0x7c000000 == 0x14000000:
        if original >> 31:
            address(30, site + 4)
        delta = ((original & 0x3ffffff) ^ 0x2000000) - 0x2000000
        code.append(branch(here(), site + 4*delta))
    elif original&0xff000010==0x54000000 or original&0x7e000000 in (0x34000000,0x36000000):
        width=14 if original&0x7e000000==0x36000000 else 19
        mask=(1<<width)-1
        delta=((original>>5&mask)^(1<<(width-1)))-(1<<(width-1))
        code.append((original&~(mask<<5))|(2<<5))
        code.append(branch(here(),site+4))
        code.append(branch(here(),site+4*delta))
    elif original&0xff000000 in (0x18000000,0x58000000,0x98000000):
        # Integer literal load. Use its own destination as the temporary base.
        dst=original&31
        if dst in (18,31):
            raise ValueError('unsupported literal destination')
        delta=((original>>5&0x7ffff)^0x40000)-0x40000
        address(dst,site+4*delta)
        op=(0xb9400000,0xf9400000,0xb9800000)[original>>30]
        code.append(op|dst<<5|dst)
        code.append(branch(here(),site+4))
    elif original&0x1f000000==0x10000000:
        imm=((original>>5&0x7ffff)<<2)|(original>>29&3)
        imm=(imm^0x100000)-0x100000
        dest=(site&~4095)+(imm<<12) if original>>31 else site+imm
        if original&31==31:
            raise ValueError('invalid ADR replay register')
        address(original&31,dest)
        code.append(branch(here(),site+4))
    else:
        # Only PC-independent words audited in the profile are replayable.
        code.append(original)
        code.append(branch(here(), site + 4))
    return struct.pack(f'<{len(code)}I', *code)


def direct_chain(pc,chain):
    # Explicit register-only pipeline. Keep LR across calls, pass x0/v0 on.
    code=[0xa9bf7bfd]  # stp x29,x30,[sp,#-16]!
    for target,_,counter,gate in chain:
        for addr in (gate,counter):
            pages=(addr>>12)-((pc+4*len(code))>>12)
            offset=(addr&4095)<<8
            code.extend([0x90000010|(pages&3)<<29|((pages>>2)&0x7ffff)<<5,
                         0xb9400211|offset])
            if addr==gate:
                skip=len(code)
                code.append(0)
            else:
                code.extend([0x11000631,0xb9000211|offset])
        code.append(branch(pc+4*len(code),target,True))
        code[skip]=0x35000011|((len(code)-skip)<<5)  # cbnz w17,next
    code.extend([0xa8c17bfd,0xd65f03c0])
    return struct.pack(f'<{len(code)}I',*code)


def function_groups(main,sites):
    """Index edits by the title's MOD0 .eh_frame_hdr (data-relative sdata4)."""
    entries=[]
    if len(main)>=8:
        mod=word(main,4)
        if mod+24<=len(main) and main[mod:mod+4]==b'MOD0':
            start,end=struct.unpack_from('<ii',main,mod+16)
            start,end=start+mod,end+mod
            if (0<=start<=end-12 and end<=len(main) and
                    main[start:start+4]==bytes.fromhex('011b033b')):
                count=word(main,start+8)
                if count<=(end-start-12)//8:
                    entries=[start+entry for entry,_ in struct.iter_unpack(
                        '<ii',memoryview(main)[start+12:start+12+count*8])]
                    if any(a>b for a,b in zip(entries,entries[1:])):
                        entries=[]
    groups={}
    for site in sorted(sites):
        idx=bisect.bisect_right(entries,site)-1
        key=entries[idx] if idx>=0 and 0<=entries[idx]<=site<layout.current().text else site
        groups.setdefault(key,[]).append(site)
    return groups


def merge_functions(main,changes):
    # macOS executes the rewritten main in place. Stage sparse windows so that
    # untouched instructions (including engine and IPS edits) retain their PCs.
    staged=[]
    for sites in function_groups(main,changes).values():
        lo,hi=sites[0],sites[-1]+4
        if lo<0 or hi>len(main) or any(s&3 for s in sites):
            raise ValueError('function edit outside main')
        body=bytearray(main[lo:hi])
        for site in sites:
            struct.pack_into('<I',body,site-lo,changes[site])
        staged.append((lo,body))
    for lo,body in staged:
        main[lo:lo+len(body)]=body


def prepare_group(main,patch,patch_off,modules):
    from subsdk_runtime import embed
    jobs, hooks, changes = [], [], {}
    for slot,plan,image in modules:
        for site,expected in plan['checks']:
            if word(main,site)!=expected:
                raise ValueError(f'{slot}: changed main+{site:#x}')
        result = plan['service'][1]
        count = word(result,0)
        external={w['index']:w['before'] for w in plan.get('module_writes',())}
        external.update(dict.fromkeys(plan.get('peer_updates',()),0))
        if count!=len(plan['hooks'])+len(plan['writes'])+len(external):
            raise ValueError('inconsistent service directory')
        originals = [external[i] if i in external else word(main,word(result,4+i*16)) for i in range(count)]
        patch.extend(struct.pack(f'<{count}I',*originals))
        start,length,module = embed(patch,patch_off,plan,image)
        patch.extend(bytes(-(patch_off+len(patch)) % PAGE))
        jobs.append((int(slot[-1]),start,length,len(hooks)))
        for site,cb,orig in plan['hooks']:
            hooks.append((site,cb,orig,module,plan))
        for edit in plan['writes']:
            if edit.get('data'):
                continue  # replay after game relocations
            site,ins = edit['site'],edit['word']
            if site in changes or word(main,site)!=edit['before']:
                raise ValueError(f'conflicting function patch at {site:#x}')
            if edit['far'] is not None:
                pages = ((module+edit['far'])>>12)-(site>>12)
                if not -(1<<20)<=pages<(1<<20):
                    raise ValueError('far jump out of ADRP range')
                ins = 0x90000000 | (pages&3)<<29 | ((pages>>2)&0x7ffff)<<5 | (ins&31)
            changes[site]=ins
    return jobs,hooks,changes


def emit(main, patch, patch_off, image, plan):
    for site, expected in plan['checks']:
        if word(main, site) != expected:
            raise ValueError(f'conflict at main+{site:#x}, expected {expected:#x}')
    group = plan['group']
    jobs,hooks,changes = prepare_group(main,patch,patch_off,group)
    from subsdk_policy import chains as inline_chains
    chains=inline_chains([(s,p) for s,p,_ in group])
    members={s:[] for s in chains}
    sites_at = patch_off+len(patch)
    for index,(site,cb,_,module,job) in enumerate(hooks):
        if site in chains:
            members[site].append((index,module+cb,cb in job['float']))
        patch.extend(struct.pack('<I',site | (0x80000000 if site in chains else 0)))
    if chains:
        gates=patch_off+len(patch)
        patch.extend(bytes(4*len(hooks)))
    patch.extend(bytes(-(patch_off+len(patch)) % PAGE))
    counters = patch_off+len(patch)
    patch.extend(bytes((4*len(hooks)+PAGE-1)&-PAGE))
    code_at = patch_off+len(patch)
    blob = bytearray(0xc010)
    count = len(hooks)
    # Debug directory in the digest-bound RX part, outside the runtime veneers.
    struct.pack_into('<8sI', blob, 0xc000, b'MNGHOOK1', count)
    # Store offsets relative to the image end, after emitting all wrappers.
    cursor = 0
    base = code_at
    for index, (site, cb, original, module, plan) in enumerate(hooks):
        chain=None
        if site in chains:
            if members[site][0][0]!=index:
                continue
            chain=[(addr,fp,counters+4*i,gates+4*i) for i,addr,fp in members[site]]
        if site in changes or word(main, site) != original:
            raise ValueError(f'duplicate or incompatible site {site:#x}')
        if plan.get('direct') and chain:
            body=direct_chain(base+cursor,chain)
        elif plan.get('direct'):
            # B can replace a non-call instruction with live x16/x17.
            jump = site in plan.get('jumps',())
            words = [0xa9bf47f0] if jump else []  # stp x16,x17,[sp,#-16]!
            target = counters+4*index
            pages = (target>>12)-((base+cursor+4*len(words))>>12)
            offset = (target&4095)<<8
            words.extend([0x90000010 | (pages&3)<<29 | ((pages>>2)&0x7ffff)<<5,
                          0xb9400211|offset,0x11000631,0xb9000211|offset])
            if jump:
                words.append(0xa8c147f0)  # ldp x16,x17,[sp],#16
            words.append(branch(base+cursor+4*len(words),module+cb))
            body = struct.pack(f'<{len(words)}I',*words)
        else:
            body = wrapper(base+cursor, site, original, (module+cb, cb in plan['float']),
                       {base+k: v for k, v in plan['pointers'].items()},
                       {base+k: v for k, v in plan['constants'].items()}, counters+4*index,chain)
        patch.extend(body)
        changes[site] = branch(site, base+cursor, plan.get('direct',False) and site not in plan.get('jumps',()))
        print(f"AOT {plan['name']} main+{site:#x} -> {base+cursor:#x} callback {cb:#x}")
        cursor += len(body)
    base = (patch_off+len(patch)+PAGE-1)&-PAGE
    end = base+len(blob)
    struct.pack_into('<8s4I',blob,0xbfb0,b'EXLSVC05' if chains else b'EXLSVC04',len(jobs),0x9000,end-sites_at,end-counters)
    for i,(slot,start,length,first) in enumerate(jobs):
        struct.pack_into('<4I',blob,0x9000+16*i,slot,end-start,length,first)
    merge_functions(main,changes)
    patch.extend(bytes(base-patch_off-len(patch)) + blob)
    return base
