import sys, math, collections, re
path = sys.argv[1]
pos = {}
names = {}
for line in open(path, encoding='utf-8'):
    if line.startswith('ENTITY '):
        m = re.match(r'ENTITY (\d+) \d+ "([^"]*)" (\S+) (\S+) (\S+)', line)
        pos[int(m.group(1))] = (float(m.group(3)), float(m.group(5)))
        names[int(m.group(1))] = m.group(2)
kinds = collections.Counter()
pieces = {i: n for i, n in names.items() if i > 7 and '_' in n}
def kind(n):
    return n.rsplit('_', 1)[0]
for tile in (32, 64):
    pairs = collections.Counter()
    for i, n in pieces.items():
        x, z = pos[i]
        pairs[(kind(n), math.floor((x + 150) / tile), math.floor((z + 150) / tile))] += 1
    tiles = {(a, b) for (_, a, b) in pairs}
    print(f"tile {tile} m: pieces {len(pieces)}, kinds {len({kind(n) for n in pieces.values()})}, tiles used {len(tiles)}, (kind, tile) pairs {len(pairs)}, max per pair {max(pairs.values())}, mean per pair {len(pieces)/len(pairs):.1f}, x3 levels {3*len(pairs)}")
