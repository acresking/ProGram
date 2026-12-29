"""Lets a fresh checkout continue an earlier compile.

Compilers decide what to rebuild by file times, and a checkout gives every file a new one.
  save SRC FILE     writes the hash and time of every source file
  restore SRC FILE  gives the old time back to every file whose content is still the same
"""
import hashlib
import json
import os
import sys

SKIP = {'.git', '__pycache__'}


def files(root):
    for folder, dirs, names in os.walk(root):
        dirs[:] = [d for d in dirs if d not in SKIP and not os.path.islink(os.path.join(folder, d))
                   and not (folder == root and d == 'out')]
        for name in names:
            if name in SKIP:  # .git is a file in submodules
                continue
            path = os.path.join(folder, name)
            if not os.path.islink(path) and os.path.isfile(path):
                yield os.path.relpath(path, root).replace(os.sep, '/'), path


def digest(path):
    h = hashlib.sha1()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


mode, root, store = sys.argv[1:]
if mode == 'save':
    with open(store, 'w', encoding='utf-8') as f:
        json.dump({name: [digest(p), os.stat(p).st_mtime_ns] for name, p in files(root)}, f)
elif mode == 'restore':
    with open(store, encoding='utf-8') as f:
        old = json.load(f)
    same = changed = 0
    for name, path in files(root):
        entry = old.get(name)
        if entry and entry[0] == digest(path):
            os.utime(path, ns=(entry[1], entry[1]))
            same += 1
        else:
            changed += 1
            if changed <= 40:
                print('changed:', name)
    print(f'{same} files unchanged since the saved build, {changed} new or changed')
else:
    sys.exit('save or restore')
