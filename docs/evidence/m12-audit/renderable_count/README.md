# Renderable count on the generated district (plan review fix)

Measured 2026-12-17 on 5800X / -, no engine code changed. It answers how many Filament renderables the instanced
design of `MILESTONE_12_PLAN.md` 2.1 would make with fixed ground tiles.

```
python -I tools/district/generate_district.py --pieces 20000 --seed 1 --out <scratch>/d20k
python -I docs/evidence/m12-audit/renderable_count/tiles.py <scratch>/d20k/district.scene
```

`tiles.py` takes each piece's kind from its entity name (`<category>_<kind>_<n>`), its tile from its x and z, and
counts (kind, tile) pairs. The 200 kinds stand in for the 200 meshes. Output (`tiles_out.txt`):

- 32 m tiles: 100 tiles used, **11,591** (kind, tile) pairs, at most 11 and on average 1.7 pieces each; 34,773 with
  three levels of detail.
- 64 m tiles: 25 tiles used, 4,875 pairs, at most 15 and on average 4.1 pieces each; 14,625 with three levels.

So fixed small tiles give almost no instancing on this district, and more renderables than the 10,000 at which
Filament's handle arena was full in the baseline. The plan now sizes tiles per set by instance count.
