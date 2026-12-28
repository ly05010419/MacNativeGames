#!/usr/bin/env python3
"""Merge a base XCI/NSP and an update NSP with the pinned hactool BKTR reader.

Temporary common-ticket keys are private files, never arguments or log output.
The caller additionally verifies the resulting image against its known version hash.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
if __package__:
    from .extract_exefs import (load_keys, container_entries, common_tickets, nca_inventory,
                                program_nca, record_offset, require)
    from .extract_romfs import index_romfs
    from . import merge_failure
else:
    from extract_exefs import (load_keys, container_entries, common_tickets, nca_inventory,
                               program_nca, record_offset, require)
    from extract_romfs import index_romfs
    import merge_failure


def copy_range(source, offset, size, target):
    with source.open('rb') as src, target.open('wb') as dst:
        src.seek(offset)
        while size:
            data = src.read(min(size, 8 << 20))
            require(bool(data), 'Truncated NCA')
            dst.write(data)
            size -= len(data)


def write_hactool_keyset(keys, path):
    """Give hactool only the valid NCA keys it needs, in a private temporary file."""
    selected = {}
    for name, value in keys.items():
        length = (32 if name == 'header_key' else 16 if re.fullmatch(
            r'(?:key_area_key_(?:application|ocean|system)|titlekek|master_key)_[0-9a-f]{2}', name)
            else None)
        if length is not None and len(value) == length:
            selected[name] = value
    require('header_key' in selected, 'Missing valid header_key for hactool')
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, 'w') as stream:
        for name in sorted(selected):
            stream.write(f'{name} = {selected[name].hex()}\n')


def merge_failures(log):
    """The lines of hactool's merge log that say something failed."""
    return [line for line in log.splitlines() if re.search(r'\(FAIL\)|\(INVALID\)|Failed to|Error:', line)]


def signatures_only(failures, pinned_sha256):
    """True when the only failures are the update NCA's header and NPDM signatures and the merged RomFS has a pinned
    hash: a combined card's update (split_card.py) was re-encrypted with standard crypto, which breaks those signatures
    while its data hashes hold, so the pinned hash of the merge roots the integrity instead of the signature."""
    return bool(failures) and pinned_sha256 is not None and all(
        re.match(r'\s*(Fixed-Key|NPDM) Signature \(FAIL\)', line) for line in failures)


def merge(base, update, keys_path, hactool, output, *, base_romfs=None, title_id, pinned_sha256=None):
    require(isinstance(title_id, str) and re.fullmatch(r'[0-9A-Fa-f]{16}', title_id),
            'Expected a 16-digit title ID')
    title_id = title_id.upper()
    require(not output.exists(), 'Output exists')
    keys = load_keys(keys_path)
    inputs = []
    tickets = {}
    sources = ((update, True),) if base_romfs else ((base, False), (update, True))
    for source, is_update in sources:
        with source.open('rb') as f:
            kind, entries = container_entries(f, source.stat().st_size)
            require(not is_update or kind == 'nsp', 'Update must be an NSP')
            found = common_tickets(f, entries)
            for rights, key in found.items():
                require(rights not in tickets or tickets[rights] == key, 'Conflicting common tickets')
                tickets[rights] = key
            record, header = program_nca(nca_inventory(f, entries, keys), update=is_update,
                                         title_id=title_id,
                                         allow_combined=kind == 'xci' and not is_update)
            rights = header[0x230:0x240]
            require(rights == bytes(16) or rights in tickets, 'Missing common ticket')
            inputs.append((source, record, header))
    sections = [i for i in range(4) if inputs[-1][2][0x400+i*512+4] == 4]
    require(len(sections) == 1, 'Expected one BKTR section')
    output.parent.mkdir(parents=True, exist_ok=True)
    require(shutil.disk_usage(output.parent).free > inputs[-1][1]['size'] + 18*(1 << 30),
            'Need about 19 GiB free for the temporary update NCA and merged image')
    if base_romfs:
        require(Path(base_romfs).is_file(), 'Previous-version RomFS is missing')
    with tempfile.TemporaryDirectory(prefix='update-merge-', dir=output.parent) as tmp:
        tmp = Path(tmp)
        hactool_keys = tmp/'hactool.keys'
        write_hactool_keyset(keys, hactool_keys)
        keyfile = tmp/'title.keys'
        fd = os.open(keyfile, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, 'w') as f:
            for rights, key in tickets.items():
                f.write(f'{rights.hex()} = {key.hex()}\n')
        source, record, _ = inputs[-1]
        copy_range(source, record_offset(record), record['size'], tmp/'update.nca')
        result = tmp/'result'
        result.mkdir()
        base_arg = '--baseromfs='+str(Path(base_romfs).resolve()) if base_romfs else '--basenca='+str(base.resolve())
        environment = dict(os.environ, MNG_TITLE_KEYS=str(keyfile))
        environment.pop('MNG_BASE_RANGE_OFFSET', None); environment.pop('MNG_BASE_RANGE_SIZE', None)
        if not base_romfs:
            environment.update(MNG_BASE_RANGE_OFFSET=str(record_offset(inputs[0][1])),
                               MNG_BASE_RANGE_SIZE=str(inputs[0][1]['size']))
        command = [str(hactool.resolve()), '-x', '-y', '--disablekeywarns', '--suppresskeys',
                   '-k', str(hactool_keys), base_arg,
                   f'--section{sections[0]}='+str(result/'romfs.bin'), str(tmp/'update.nca')]
        with (result/'merge.log').open('w') as log:
            code = subprocess.run(command, env=environment,
                                  stdout=log, stderr=subprocess.STDOUT).returncode
        log = (result/'merge.log').read_text()
        failures = merge_failures(log)
        unsigned = signatures_only(failures, pinned_sha256)
        if code or failures:
            (output.parent/(output.name+'-failure.log')).write_text(log)
        require(code == 0 and (not failures or unsigned), merge_failure.why(log, code))
        require(all(re.search(rf'Level {i} \(GOOD\)', log) for i in range(6)), 'Missing verified IVFC levels')
        image = result/'romfs.bin'
        with image.open('rb') as f:
            digest = hashlib.file_digest(f, 'sha256').hexdigest()
        files = index_romfs(image)
        require(not unsigned or digest == pinned_sha256, 'Merged RomFS of an unsigned update differs from the pinned hash')
        report = dict(status='pass', romfs_size=image.stat().st_size, romfs_sha256=digest, files=files,
                      integrity='BKTR merge; all six IVFC levels verified' +
                                ('; update NCA signature fails (re-encrypted card), merged RomFS matches the pinned hash'
                                 if unsigned else ''))
        (result/'index.json').write_text(json.dumps(report, indent=2)+'\n')
        result.rename(output)
    print(json.dumps(dict(status='pass', files=len(files), sha256=digest)))


def main(default_title_id=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('base', type=Path)
    parser.add_argument('update', type=Path)
    parser.add_argument('--keys', required=True, type=Path)
    parser.add_argument('--hactool', required=True, type=Path)
    parser.add_argument('--title-id', required=default_title_id is None, default=default_title_id,
                        type=lambda value: value.upper(),
                        help='base title ID, for selecting a game from a combined XCI')
    parser.add_argument('--base-romfs', type=Path, help='full decrypted base IVFC section, including hash levels (not a raw RomFS image)')
    parser.add_argument('--pinned-sha256', help='the merged RomFS\'s pinned SHA-256: an update whose only failures are '
                        'its NCA header and NPDM signatures (a re-encrypted card) is accepted when the merge matches it')
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    merge(args.base, args.update, args.keys, args.hactool, args.output,
          base_romfs=args.base_romfs, title_id=args.title_id, pinned_sha256=args.pinned_sha256)


if __name__ == '__main__':
    main()
