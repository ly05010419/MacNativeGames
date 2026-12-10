"""SHA-256 of a port's large build inputs, each read once while it stays the same file (build_app.seed_digests and
record_verified do this for Tears of the Kingdom's game files and seed): a 6 GB RomFS checked against its pin at every
build and every update is read again only when it changed.

    digests = Digests(work / 'build/verified-inputs.json')
    if digests.sha256(path) == pinned: ...
    digests.save()   # after every check passed

A file is taken to be unchanged while its identity (shader_data.identity: device, inode, size, modification and change
times) is the one recorded with its digest; a copy, a rewrite or a touch gives it another identity and it is read again."""
import json
import os
from pathlib import Path

from tools.port_app.shader_data import file_sha256, identity

SCHEMA = 1


class Digests:
    """The record at `record` (JSON: {"schema": 1, "files": {absolute path: [identity..., sha256]}}); an unreadable or
    foreign one is ignored, so every file is read."""

    def __init__(self, record):
        self.record = Path(record)
        self.known = {}
        self.used = {}
        try:
            data = json.loads(self.record.read_text())
        except (OSError, ValueError):
            data = None
        if isinstance(data, dict) and data.get('schema') == SCHEMA and isinstance(data.get('files'), dict):
            self.known = data['files']

    def sha256(self, path):
        """The file's SHA-256: the recorded one while its identity is the recorded one, else read."""
        key = str(Path(path).resolve())
        ident = identity(path)
        entry = self.known.get(key)
        if isinstance(entry, list) and len(entry) == len(ident) + 1 and entry[:-1] == ident:
            digest = entry[-1]
        else:
            digest = file_sha256(path)
        self.used = {**self.used, key: [*ident, digest]}
        return digest

    def read_again(self):
        """How many of the files asked for were read (not taken from the record)."""
        return sum(1 for key, entry in self.used.items() if self.known.get(key) != entry)

    def save(self):
        """The record with every file asked for this time (and the others' entries as they were), written whole."""
        self.record.parent.mkdir(parents=True, exist_ok=True)
        files = {**self.known, **self.used}
        tmp = self.record.with_name(f'{self.record.name}.{os.getpid()}.tmp')
        tmp.write_text(json.dumps({'schema': SCHEMA, 'files': files}, separators=(',', ':')))
        tmp.replace(self.record)
