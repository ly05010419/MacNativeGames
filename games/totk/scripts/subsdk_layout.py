"""Bind every nested rewrite/probe operation to the same main build."""
from contextvars import ContextVar
from functools import wraps
from inspect import signature
from pathlib import Path
import re
from typing import NamedTuple

class Layout(NamedTuple):
    build: str
    text: int
    ro: int
    rw: int
    size: int

ROOT = Path(__file__).resolve().parents[1]/'runtime'
def parse(section):
    fields = dict(re.findall(r'#define EXL_(\w+) (\S+)', section))
    return Layout(fields['BUILD'].strip('"'), *(int(fields[k],16) for k in ('TEXT_END','RO','INPUT','SIZE')))

SW1 = parse((ROOT/'subsdk_layout.h').read_text())
VERSIONS = {p.build:p for p in (SW1,)}
_active = ContextVar('main_layout', default=SW1)
current = _active.get

def scoped(fn):
    sig = signature(fn)
    @wraps(fn)
    def call(*args, **kwargs):
        build = sig.bind(*args, **kwargs).arguments['build'][:32].lower()
        if build not in VERSIONS:
            raise ValueError('unsupported game build')
        token = _active.set(VERSIONS[build])
        try:
            return fn(*args, **kwargs)
        finally:
            _active.reset(token)
    return call
