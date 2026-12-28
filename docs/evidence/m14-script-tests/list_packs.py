"""Looks for script tests in the packs of the built APKs (Milestone 14, slice T1).

    python -I docs/evidence/m14-script-tests/list_packs.py <apk folder>

Reads each pack's index (Engine/Assets/include/engine/assets/content_pack.h). Exit code 1 when a pack holds a test."""
import glob
import os
import struct
import sys
import zipfile

wrong = 0
for apk in sorted(glob.glob(os.path.join(sys.argv[1], '*.apk'))):
    pack = zipfile.ZipFile(apk).read('assets/game/Game.pak')
    magic, version, count, at, size = struct.unpack_from('<8sIIQQ', pack)
    assert magic == b'IDLYPAK1' and version == 1
    paths = []
    for _ in range(count):
        length, = struct.unpack_from('<H', pack, at)
        paths.append(pack[at + 2:at + 2 + length].decode('utf-8'))
        at += 2 + length + 8 + 8 + 32
    tests = [p for p in paths if p.lower().startswith('tests/') or p.lower().endswith('.test')]
    wrong += len(tests)
    kinds = {}
    for p in paths:
        kinds[os.path.splitext(p)[1] or p] = kinds.get(os.path.splitext(p)[1] or p, 0) + 1
    print(f'{os.path.basename(apk)}: {count} files, {len(tests)} tests {tests}; ' + ', '.join(f'{n} {k}' for k, n in sorted(kinds.items())))
sys.exit(1 if wrong else 0)
