#!/usr/bin/env python3
"""Emit the iOS executable sections for the already patched guest modules."""
import hashlib, json, sys
from pathlib import Path

PG = 0x4000
def up(n): return (n + PG - 1) & ~(PG - 1)

root, out = Path(sys.argv[1]), Path(sys.argv[2])
args = sys.argv[3:]
text_dir = None
if '--text-dir' in args:
    i = args.index('--text-dir')
    text_dir = Path(args[i + 1])
    del args[i:i + 2]
nro_dir = None
if '--nro-dir' in args:
    i = args.index('--nro-dir')
    nro_dir = Path(args[i + 1])
    del args[i:i + 2]
nro_manifest = None
if '--nro-manifest' in args:
    i = args.index('--nro-manifest')
    nro_manifest = Path(args[i + 1])
    del args[i:i + 2]
# --alt-text <name>=<dir>: a second exported text of that module, as section __<name>x0f, which a loader can map in place
# of x0 (Animal Crossing's main with the 60 FPS speed corrections applied, exported with ACNH_FPS=60: games/acnh/runtime/
# loader.c map_module). Its hash is the header's x0alt ("" for a module without one).
alt = {}
while '--alt-text' in args:
    i = args.index('--alt-text')
    module, folder = args[i + 1].split('=', 1)
    alt[module] = Path(folder)
    del args[i:i + 2]
names = args
asm = ['// Generated from the locally verified game modules.']
entries = []
flags = []
for name in names:
    image = root / f'{name}.patched.bin'
    hdr = dict(line[2:].split() for line in (root / f'{name}.fixups.tsv').read_text().splitlines())
    data = image.read_bytes(); text_end = int(hdr['TEXT_END'], 16); patch = int(hdr['PATCH_OFF'], 16)
    text_image = (text_dir / f'{name}.x0.bin') if text_dir else image
    text_data = text_image.read_bytes() if text_dir else data
    key = int(hdr['KEY_PAGE_OFF'], 16); size = int(hdr.get('FILE_IMAGE_LEN', f'{len(data):x}'), 16)
    x0, x1 = up(text_end), up(len(data))
    if len(text_data) != x0:
        raise ValueError(f'{name}: exported x0 must be exactly {x0:#x} bytes, got {len(text_data):#x}')
    lead = int(hdr.get('PATCH_LEAD', '0'), 16)
    if lead:
        # A leading patch area (patch_nso.py PATCH_LEAD; Metroid Dread's and Red Dead Redemption's main, whose .bss puts a
        # patch area after the image out of branch reach): the file is the patch area [0, lead), then the image up to the
        # end of data. x0 and w are the image (file offset lead on), x1 the patch area; .bss and the key page are not in
        # the file and stay the loader's zero fill (loader.c map_module), so a 1.2 GiB .bss is not in the app.
        if lead % PG or patch != -lead or len(data) % PG or lead + x0 > len(data) or key % PG or len(data) - lead > key:
            raise ValueError(f'{name}: invalid leading patch layout')
        parts = [(f'__TOTKX,__{name}x0', lead, lead + x0), (f'__TOTK{name}W,__img', lead + x0, len(data)), (f'__TOTKX,__{name}x1', 0, lead)]
    elif patch < 0:
        file_end = int(hdr['FILE_IMAGE_LEN'], 16)
        if file_end % PG or x0 > file_end or key % PG: raise ValueError(f'{name}: invalid far patch layout')
        parts = [(f'__TOTKX,__{name}x0', 0, x0), (f'__TOTK{name}W,__img', x0, file_end), (f'__TOTKX,__{name}x1', file_end, x1)]
    else:
        if patch % PG or x0 > key or key + PG > patch: raise ValueError(f'{name}: invalid patch layout')
        parts = [(f'__TOTKX,__{name}x0', 0, x0), (f'__TOTK{name}W,__img', x0, patch), (f'__TOTKX,__{name}x1', patch, x1)]
    hashes=[]
    for sect, lo, hi in parts:
        if any(len(s) > 16 for s in sect.split(',')): raise ValueError(f'{name}: Mach-O section name too long: {sect}')
        asm += [f'    .section {sect}', '    .p2align 14']
        section_image = text_image if sect == f'__TOTKX,__{name}x0' else image
        if sect == f'__TOTKX,__{name}x0':
            chunk_source = text_data
            if text_dir: lo, hi = 0, x0   # the exported text starts at its own offset 0, also after a leading patch area
        else: chunk_source = data
        # The patch area as the export left it (loader.c export-ios: Breath of the Wild's exclusive-acquire patch changes it)
        x1_export = text_dir / f'{name}.x1.bin' if text_dir else None
        if sect == f'__TOTKX,__{name}x1' and x1_export and x1_export.is_file():
            x1_data = x1_export.read_bytes()
            if len(x1_data) != hi - lo: raise ValueError(f'{name}: exported x1 must be exactly {hi - lo:#x} bytes, got {len(x1_data):#x}')
            section_image, chunk_source, lo, hi = x1_export, x1_data, 0, hi - lo
        real = max(0, min(hi, len(chunk_source))-lo)
        if real: asm += [f'    .incbin "{section_image.resolve()}", {lo:#x}, {real:#x}']
        if hi-lo > real: asm += [f'    .space {hi-lo-real:#x}']
        asm += ['    .p2align 14']
        chunk=chunk_source[lo:min(hi,len(chunk_source))] if lo < len(chunk_source) else b''
        if len(chunk)<hi-lo: chunk += bytes(hi-lo-len(chunk))
        hashes.append(hashlib.sha256(chunk).hexdigest())
    x0alt = ''
    if name in alt:
        alt_image = alt[name] / f'{name}.x0.bin'
        alt_data = alt_image.read_bytes()
        if len(alt_data) != x0:
            raise ValueError(f'{name}: the alternative text must be exactly {x0:#x} bytes, got {len(alt_data):#x}')
        asm += [f'    .section __TOTKX,__{name}x0f', '    .p2align 14', f'    .incbin "{alt_image.resolve()}"', '    .p2align 14']
        x0alt = hashlib.sha256(alt_data).hexdigest()
    entries.append({'name':name,'x0':hashes[0],'w':hashes[1],'x1':hashes[2],'x0alt':x0alt})
    flags.append(f'-Wl,-segprot,__TOTK{name}W,rw,rw')
def is_sha256_hex(s):
    return len(s) == 64 and all(c in '0123456789abcdef' for c in s)

def load_nro_manifest(path):
    """Parse build/game-data/<version>/nro.txt into {digest: {'patched.bin': sha, 'fixups.tsv': sha, 'gates.tsv': sha}}."""
    if not path.is_file():
        raise ValueError(f'NRO manifest missing: {path}')
    required = ('patched.bin', 'fixups.tsv', 'gates.tsv')
    manifest = {}
    for lineno, raw in enumerate(path.read_text().splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith('#'):
            continue
        parts = line.split()
        if len(parts) != 2:
            raise ValueError(f'{path}:{lineno}: invalid NRO manifest line')
        rel, expected_sha = parts
        if not rel.startswith('nro/') or not is_sha256_hex(expected_sha):
            raise ValueError(f'{path}:{lineno}: invalid NRO manifest entry: {line}')
        name = rel[4:]
        dot = name.find('.')
        if dot < 0:
            raise ValueError(f'{path}:{lineno}: invalid NRO filename: {name}')
        digest, suffix = name[:dot], name[dot + 1:]
        if not is_sha256_hex(digest) or suffix not in required:
            raise ValueError(f'{path}:{lineno}: invalid NRO artifact: {name}')
        entry = manifest.setdefault(digest, {})
        if suffix in entry:
            raise ValueError(f'{path}:{lineno}: duplicate NRO artifact: {rel}')
        entry[suffix] = expected_sha
    if not manifest:
        raise ValueError(f'{path}: NRO manifest is empty')
    for digest, files in sorted(manifest.items()):
        missing = [s for s in required if s not in files]
        if missing:
            raise ValueError(f'{path}: NRO {digest} missing manifest entries: {", ".join(missing)}')
    return manifest

nro_entries = []
if (nro_dir is None) != (nro_manifest is None):
    raise ValueError('--nro-dir and --nro-manifest must be given together')
if nro_manifest is not None:
    manifest_nros = load_nro_manifest(nro_manifest)
    if manifest_nros and not nro_dir.is_dir():
        raise ValueError(f'NRO directory missing: {nro_dir}')
    for idx, digest in enumerate(sorted(manifest_nros)):
        expected = manifest_nros[digest]
        for suffix in ('patched.bin', 'fixups.tsv', 'gates.tsv'):
            artifact = nro_dir / f'{digest}.{suffix}'
            if not artifact.is_file():
                raise ValueError(f'NRO {digest}: missing {suffix}')
            actual_sha = hashlib.sha256(artifact.read_bytes()).hexdigest()
            if actual_sha != expected[suffix]:
                raise ValueError(f'NRO {digest}: {suffix} SHA-256 {actual_sha} differs from manifest {expected[suffix]}')
        image = nro_dir / f'{digest}.patched.bin'
        gates = nro_dir / f'{digest}.gates.tsv'
        if gates.stat().st_size:
            raise ValueError(f'NRO {digest}: non-empty gates.tsv is not supported on iOS')
        hdr = dict(line[2:].split() for line in (nro_dir / f'{digest}.fixups.tsv').read_text().splitlines() if line.startswith('# '))
        data = image.read_bytes()
        text_end = int(hdr['TEXT_END'], 16); data_off = int(hdr['DATA_OFF'], 16)
        key = int(hdr['KEY_PAGE_OFF'], 16); patch = int(hdr['PATCH_OFF'], 16)
        x0, x1 = up(text_end), up(len(data))
        if patch % PG or key % PG or x0 > key or key + PG > patch or patch > len(data):
            raise ValueError(f'NRO {digest}: invalid patch layout')
        tag = f'nro{idx}'
        parts = [(f'__TOTKX,__{tag}x0', 0, x0), (f'__TOTK{tag}W,__img', x0, patch), (f'__TOTKX,__{tag}x1', patch, x1)]
        hashes = []
        for sect, lo, hi in parts:
            if any(len(s) > 16 for s in sect.split(',')):
                raise ValueError(f'NRO {digest}: Mach-O section name too long: {sect}')
            asm += [f'    .section {sect}', '    .p2align 14']
            real = max(0, min(hi, len(data)) - lo)
            if real: asm += [f'    .incbin "{image.resolve()}", {lo:#x}, {real:#x}']
            if hi - lo > real: asm += [f'    .space {hi - lo - real:#x}']
            asm += ['    .p2align 14']
            chunk = data[lo:min(hi, len(data))] if lo < len(data) else b''
            if len(chunk) < hi - lo: chunk += bytes(hi - lo - len(chunk))
            hashes.append(hashlib.sha256(chunk).hexdigest())
        nro_entries.append({'digest': digest, 'tag': tag, 'x0': hashes[0], 'w': hashes[1], 'x1': hashes[2],
                            'file_size': len(data), 'text_end': text_end, 'data_off': data_off, 'key_off': key, 'patch_off': patch})
        flags.append(f'-Wl,-segprot,__TOTK{tag}W,rw,rw')
flags.append('-Wl,-segprot,__TOTKX,r-x,r-x')
out.write_text('\n'.join(asm)+'\n')
header = ['/* Generated locally; hashes bind app contents to the verified rewrites. */',
          '#include <stdint.h>',
          'typedef struct { const char *name, *x0, *w, *x1, *x0alt; } IosEmbed;', 'static const IosEmbed ios_embed[] = {']
header += [f'{{"{e["name"]}","{e["x0"]}","{e["w"]}","{e["x1"]}","{e["x0alt"]}"}},' for e in entries]
header += ['};',
           'typedef struct { const char *digest, *tag, *x0, *w, *x1; uint64_t file_size, text_end, data_off, key_off, patch_off; } IosNroEmbed;',
           'static const IosNroEmbed ios_nro_embed[] = {']
header += [f'{{"{e["digest"]}","{e["tag"]}","{e["x0"]}","{e["w"]}","{e["x1"]}",{e["file_size"]}ULL,{e["text_end"]}ULL,{e["data_off"]}ULL,{e["key_off"]}ULL,{e["patch_off"]}ULL}},' for e in nro_entries]
header += ['{0},', '};']
(out.parent/'ios_embed.h').write_text('\n'.join(header)+'\n')
print(' '.join(flags))
