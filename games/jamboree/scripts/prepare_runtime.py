#!/usr/bin/env python3
"""Build the loader's tables from the player's validated Jamboree 2.3.0 images.

Derived from the shared-line port described in third_party/COPIES.md.
"""
import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

from inputs import EXPECTED, GAME as HERE, MODULES, check, font_rows, nro_digests, sha
sys.path.insert(0, str(HERE / 'third_party/d2r'))
from relr import decode_relr

VERSION = 'local'


def module_table(work, name):
    path = work / f'rewritten/{VERSION}/{name}.patched.bin'
    image = path.read_bytes()
    digest = hashlib.sha256(image).hexdigest()
    check(digest == EXPECTED['rewritten_sha256'][f'{name}.patched.bin'], f'Unverified rewrite: {name}')
    check(sha(work / f'extracted/{VERSION}/exefs/{name}') == EXPECTED['exefs_sha256'][name], f'Unverified ExeFS: {name}')
    layout = {}
    for line in (work / f'rewritten/{VERSION}/{name}.fixups.tsv').read_text().splitlines():
        _, key, value = line.split()
        layout[key] = int(value, 0)
    mod0 = struct.unpack_from('<I', image, 4)[0]
    check(image[mod0:mod0 + 4] == b'MOD0', 'invalid executable layout')
    dyn = mod0 + struct.unpack_from('<i', image, mod0 + 4)[0]
    tags = {}
    for offset in range(dyn, dyn + 4096 * 16, 16):
        tag, value = struct.unpack_from('<qQ', image, offset)
        if tag == 0: break
        tags[tag] = value
    else: raise ValueError('Unterminated dynamic table')
    if 4 in tags:
        nsym = struct.unpack_from('<I', image, tags[4] + 4)[0]
    else:
        raw_header = (work / f'extracted/{VERSION}/exefs/{name}').read_bytes()[:256]
        _, _, symbol_offset, symbol_size = struct.unpack_from('<IIII', raw_header, 0x90)
        check(layout['RO_OFF'] + symbol_offset == tags[6] and symbol_size % 24 == 0, 'invalid executable layout')
        nsym = symbol_size // 24
    check(tags[11] == 24 and tags[9] == 24 and tags[20] == 7, 'invalid executable layout')
    symbols = []
    for i in range(nsym):
        no, info, other, section, value, size = struct.unpack_from('<IBBHQQ', image, tags[6] + 24 * i)
        end = image.index(0, tags[5] + no, tags[5] + tags[10])
        symbols.append(dict(name=image[tags[5] + no:end].decode(), value=value, size=size,
                            defined=bool(section), binding=info >> 4, type=info & 15))
    relocs = [dict(where=where, kind=1027, symbol=0, addend=addend)
              for where, addend in decode_relr(image, tags, layout['DATA_OFF'], layout['KEY_PAGE_OFF'])]
    relocated = {reloc['where'] for reloc in relocs}
    for address, size in [(tags[7], tags[8]), (tags[23], tags[2])]:
        check(size % 24 == 0, 'invalid executable layout')
        for offset in range(address, address + size, 24):
            where, info, addend = struct.unpack_from('<QQq', image, offset)
            kind, si = info & 0xffffffff, info >> 32
            check(kind in [257, 1025, 1026, 1027] and si < nsym, 'invalid executable layout')
            check(layout['DATA_OFF'] <= where <= layout['KEY_PAGE_OFF'] - 8, 'invalid executable layout')
            check(kind != 1027 or 0 <= addend < layout['KEY_PAGE_OFF'], 'invalid executable layout')
            check(where not in relocated, 'Duplicate RELR/RELA relocation')
            relocated.add(where)
            relocs.append(dict(where=where, kind=kind, symbol=si, addend=addend))
    gates = []
    for line in (work / f'rewritten/{VERSION}/{name}.gates.tsv').read_text().splitlines():
        ret, kind, arg, original = line.split()
        check(kind in ['cntpct', 'cntvct', 'svc'], 'invalid executable layout')
        gates.append(dict(ret=int(ret, 0), timer=kind != 'svc', arg=int(arg), original=int(original, 0)))
    return dict(name=name, sha256=digest, size=len(image), layout=layout, tags=tags, symbols=symbols,
                relocs=relocs, gates=gates, ctor_flag=ctor_flag(image, tags, layout, name))


def ctor_flag(image, tags, layout, name):
    """The constructor-state word DT_INIT tests (the loader checks it reads 2 after DT_INIT).

    TotK pins the compiler's exact instruction pair; here the first adrp + ldr w (same register) in DT_INIT's first
    16 instructions is decoded, and the register pair is reported so a different shape is visible."""
    init = tags[12]
    words = [struct.unpack_from('<I', image, init + 4 * i)[0] for i in range(16)]
    for i, a in enumerate(words):
        if a & 0x9f000000 != 0x90000000: continue
        reg = a & 31
        for j in range(i + 1, len(words)):
            w = words[j]
            if w & 0xffc00000 == 0xb9400000 and (w >> 5) & 31 == reg:
                imm = ((a >> 29) & 3) | (((a >> 5) & 0x7ffff) << 2)
                imm = (imm ^ (1 << 20)) - (1 << 20)
                flag = ((init + 4 * i) & ~4095) + (imm << 12) + ((w >> 10) & 0xfff) * 4
                check(layout['DATA_OFF'] <= flag < layout['KEY_PAGE_OFF'], f'{name}: ctor flag outside data')
                print(f'{name}: DT_INIT ctor flag at {flag:#x} (adrp x{reg} at +{4*i:#x}, ldr at +{4*j:#x})')
                return flag
    raise ValueError(f'{name}: no constructor-state load in DT_INIT')


def runtime_tables(work, out):
    modules = [module_table(work, n) for n in MODULES]
    main = modules[0]
    target = '_ZN2nn2os13GetSystemTickEv'
    slot = next(r['where'] for r in main['relocs'] if main['symbols'][r['symbol']]['name'] == target and r['kind'] == 1026)
    image = (work / f'rewritten/{VERSION}/main.patched.bin').read_bytes()
    plt = []
    for address in range(main['layout']['TEXT_END'] - 0x10000, main['layout']['TEXT_END'] - 12, 4):
        a, b, c, d = struct.unpack_from('<IIII', image, address)
        if a & 0x9f00001f != 0x90000010 or b & 0xffc003ff != 0xf9400211 or d != 0xd61f0220: continue
        imm = ((a >> 29) & 3) | (((a >> 5) & 0x7ffff) << 2)
        imm = (imm ^ (1 << 20)) - (1 << 20)
        if (address & ~4095) + (imm << 12) + ((b >> 10) & 0xfff) * 8 == slot: plt.append(address)
    check(len(plt) == 1, f'PLT matches {plt}')
    lines = ['/* Generated locally from validated player images; do not commit. */']
    for n, m in enumerate(modules):
        lines.append(f'static const Reloc reloc_{n}[] = {{')
        lines.extend(f'{{{r["where"]}ULL,{r["kind"]},{r["symbol"]},{r["addend"]}LL}},' for r in m['relocs'])
        lines.append('};')
        lines.append(f'static const Symbol symbol_{n}[] = {{')
        lines.extend('{' + f'{json.dumps(s["name"])},{s["value"]}ULL,{s["size"]}ULL,{int(s["defined"])},{s["binding"]},{s["type"]}' + '},' for s in m['symbols'])
        lines.append('};')
        lines.append(f'static const Gate gate_{n}[] = {{')
        lines.extend(f'{{{g["ret"]}ULL,{g["original"]}ULL,{int(g["timer"])},{g["arg"]}}},' for g in m['gates'])
        if not m['gates']: lines.append('{0,0,0,0},')
        lines.append('};')
    lines.append('static Module modules[] = {')
    for n, m in enumerate(modules):
        l = m['layout']
        lines.append('{' + f'.name={json.dumps(m["name"])},.digest={json.dumps(m["sha256"])},.file_size={m["size"]}ULL,.text_end={l["TEXT_END"]}ULL,.ro_off={l["RO_OFF"]}ULL,.data_off={l["DATA_OFF"]}ULL,.patch_off={l["PATCH_OFF"]}ULL,.key_off={l["KEY_PAGE_OFF"]}ULL,.symbols=symbol_{n},.nsym={len(m["symbols"])},.relocs=reloc_{n},.nreloc={len(m["relocs"])},.gates=gate_{n},.ngate={len(m["gates"])},.init={m["tags"].get(12,0)}ULL,.ctor_flag={m["ctor_flag"]}ULL,.init_array={m["tags"].get(25,0)}ULL,.init_size={m["tags"].get(27,0)}ULL' + '},')
    lines.append('};')
    lines.append('static const uint64_t module_fini[] = {' + ','.join(str(m['tags'].get(13, 0)) for m in modules) + '};')
    lines.append(f'#define PROBE_PLT {plt[0]}ULL\n#define PROBE_SLOT {slot}ULL')
    (out / 'runtime_tables.h').write_text('\n'.join(lines) + '\n')
    (work / 'analysis').mkdir(exist_ok=True)
    (work / 'analysis/runtime-layout.json').write_text(json.dumps(modules, indent=2) + '\n')
    return dict(modules=len(modules), relocations=sum(len(m['relocs']) for m in modules), main_plt=hex(plt[0]))


def romfs_config(work, out):
    folder = work / f'extracted/{VERSION}/romfs'
    manifest = json.loads((folder / 'index.json').read_text())
    check(manifest['status'] == 'pass' and len(manifest['romfs_sha256']) == 64, 'invalid executable layout')
    check((folder / 'romfs.bin').stat().st_size == manifest['romfs_size'], 'invalid executable layout')
    check(manifest['romfs_sha256'] == EXPECTED['romfs_sha256'] and manifest['romfs_size'] == EXPECTED['romfs_size']
          and len(manifest['files']) == EXPECTED['romfs_files'], 'not Super Mario Party Jamboree 2.3.0')
    strings, rows = bytearray(), bytearray()
    for item in manifest['files']:
        name = item['path'].encode() + b'\0'
        rows.extend(struct.pack('<QQII', item['offset'], item['size'], len(strings), len(name)))
        strings.extend(name)
    index = struct.pack('<8sQQ', b'TOTKRFS1', len(manifest['files']), 24 + len(rows)) + rows + strings
    check(hashlib.sha256(index).hexdigest() == EXPECTED['runtime_index_sha256'], 'unverified file index')
    (folder / 'runtime-index.bin').write_bytes(index)
    (out / 'romfs_config.h').write_text(f'#define ROMFS_IMAGE_SIZE {manifest["romfs_size"]}ULL\n'
                                        f'#define ROMFS_IMAGE_SHA256 "{manifest["romfs_sha256"]}"\n'
                                        f'#define ROMFS_INDEX_SHA256 "{hashlib.sha256(index).hexdigest()}"\n')
    return dict(files=len(manifest['files']), index_bytes=len(index))


def shared_fonts_config(work, out):
    folder = Path('extracted/firmware/shared-fonts')
    rows = []
    for path, f in font_rows(work / folder):
        rows.append(f'{{"{folder / path.name}",{f["bfttf_bytes"]}ULL,{f["font_bytes"]}ULL,"{f["sha256"]}"}}')
    (out / 'shared_fonts_config.h').write_text('#define SHARED_FONT_COUNT 6\n#define SHARED_FONT_ROWS ' +
                                             ','.join(rows) + '\n')
    return len(rows)


def prepare(work):
    out = work / 'build'
    out.mkdir(parents=True, exist_ok=True)
    for name, digest in EXPECTED['rewritten_sha256'].items():
        check(sha(work / 'rewritten/local' / name) == digest, f'unverified rewrite {name}')
    table = nro_digests(work / 'rewritten/local/nro')
    lines = ['static const struct { const char *name, *sha; } jamboree_nros[] = {']
    lines.extend(f'    {{"{key}", "{digest}"}},' for key, digest in table.items())
    (out / 'nro_digests.h').write_text('\n'.join(lines) + '\n};\n')
    return dict(runtime=runtime_tables(work, out), romfs=romfs_config(work, out),
                shared_fonts=shared_fonts_config(work, out), nro_parts=len(table))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work', type=Path, required=True)
    print(json.dumps(prepare(parser.parse_args().work.resolve())))


if __name__ == '__main__':
    main()
