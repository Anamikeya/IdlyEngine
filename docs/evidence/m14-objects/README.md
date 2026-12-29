# Milestone 14, slice 2a: the object file

The format: `docs/architecture/006-scene-format.md`, "Object files" and the `INTERACT` record. PC: Ryzen 7 5800X, RTX 3080 (the GPU does nothing here).

`Objects/` holds the plan's five examples (2.1) with the arm line slice 1b settled, and `stool.object`, which is based on the chair. Their numbers are the
plan's guesses; slices 2b to 3a settle them. `object_file_tests` reads them from here.

## Errors

Every mistake 2.1 names, and each other message of the reader but a few that only data made in code can meet, is in `Tests/Assets/object_file_tests.cpp` with
its line and its words: about 210 wrong files. Besides, each word of the six files was left out, doubled or replaced in ten ways: 9,160 files, 2,774 read and
6,386 refused. Each refusal names a line of the file, and each one read is written as text that is read as the same.

Some as a person or an agent sees them:

```
Invalid object: line 9: pose 'lid_part': state 'lid' has no value 'ajar'; its values are shut and open
Invalid object: line 10: action 'a': unknown point 'back'; the points are front, side and grip
Invalid object: line 11: action 'a': this can never be: 'lid' cannot be 'open' and 'shut' at once
```

## What it costs

Measured with no build or other test beside it, 7 to 8 % CPU load from other programs (`object_file_tests --run five_hundred_object_files_are_read_in_time`, five runs):

| | |
|---|---|
| 500 object files of about 1 KB, 100 of them based on another: read from disk and checked, the first time | 59.0 to 61.0 ms |
| All 500 asked for again | 0.017 ms |
| One text of 1,067 bytes parsed and checked, no file | 13.7 to 15.0 us |

A scene of 20,000 entities, 2,000 of them interactive objects with a key, each linked to the one before it, so that one chain of links is 2,000 long
(`engine_core_tests`, case `many_keys_in_a_large_scene`, three runs):

| | |
|---|---|
| Finding an entity by its key | 0.075 us |
| Moving one of the objects | 6.3 to 6.4 us |
| Changing one object's states | 68 to 69 us; what it follows is walked for a ring, here 250 links on average |
| Renaming an entity that is no object | 2.0 to 2.2 us |

Moving and renaming were not timed before the slice, so whether they became slower is not known from these. No target of the plan speaks of any figure here.

## Nothing else changed

- Every `.scene` of the repository and the games' JSON are byte for byte the references of `docs/evidence/m12-baseline` (`engine_core_tests`,
  `headless_tests.reference_json_unchanged`).
- `packs.txt`: the packs of Third Person, Physics Shooter and Dead Signal have the SHA-256 written in `docs/evidence/m14-agent-start/README.md`.
