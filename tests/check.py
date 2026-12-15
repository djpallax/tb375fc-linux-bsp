"""Offline checks for the public integration tree. No device required."""
from pathlib import Path
import re
import subprocess

root = Path(__file__).resolve().parents[1]
files = subprocess.check_output(['git','ls-files','-z'], cwd=root).decode().strip('\0').split('\0')
for name in files:
    f = root / name
    assert not f.is_symlink(), name
    text = f.read_text()
    assert '\0' not in text, name
    assert not re.search(r'-----BEGIN[ ][^\n]*PRIVATE KEY-----|ssh-ed25519[ ]AAAA|[/]home[/][^/$]+/|192\.168\.\d+\.\d+', text), name
    if f.suffix == '.py':
        compile(text, name, 'exec')
    if text.startswith(('#!/bin/sh', '#!/bin/bash', '#!/usr/bin/env bash')):
        subprocess.run(['bash', '-n', f], check=True)
    if f.suffix == '.md':
        for link in re.findall(r'\]\(([^()# ]+)', text):
            if ':' not in link:
                assert (f.parent / link).exists(), (name, link)
for v, archive, base, tree in (row.split() for row in (root/"kernel/sources.tsv").read_text().splitlines()):
    folder = root / 'kernel/patches' / v
    assert (folder/'series').read_text().splitlines() == sorted(p.name for p in folder.glob('*.patch'))
    assert len(archive)==64 and len(base)==len(tree)==40
print('Checked',len(files),'tracked files')
