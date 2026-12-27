# Milestone 14, slice 1a: a character held, turned and stepped

2026-12-27, windows-msvc-release (GNS on), Ryzen 7 5800X, RTX 3080. All of it is counted in ticks of 1/60 s and in metres, in
tests with no window, so neither the processor nor its load changes the figures. `measured.txt` is what the tests print; `logs/` holds
the end of the full suite, the builds' warnings, the packs and what was broken on purpose.

| Target of row 1a | Measured | Test |
|---|---|---|
| Held 600 ticks on a chair at a table: moves 0.000 m, whatever is pressed | 0.000000 m and 0.000000 degrees; its body 0.000000 m; a loose cup on the table within 1 mm (5 mm in height) | `character_mover_tests.a_character_held_on_a_chair_at_a_table_does_not_move_in_600_ticks` |
| The same for the first-person player, at a table, looking about | 0.000000 m | `gameplay_tests.a_held_player_does_not_move_in_600_ticks_whatever_is_pressed` |
| Blocked is told within 0.5 s | 30 ticks (0.5 s) after the last tick that brought it nearer at 6 cm/s or more: walking into a wall, starting at it, and the player. Sliding along a wall towards a point behind it and 1 m or 2 m to the side: after 74 and 94 ticks in all, 10.1 and 9.3 mm nearer in the last 30 | `character_mover_tests.a_walk_that_gets_no_nearer_is_told_within_half_a_second`, `a_walk_that_only_creeps_along_a_wall_is_told_too`, `gameplay_tests.a_player_walks_to_a_point_and_is_told_when_it_is_blocked` |
| Never let go where its capsule does not fit | refused in 4 places of 4 (chair and table, the middle of a cupboard, its edge, half a metre into the floor), and for the player at the table; also where a chair was moved to in the same tick. Moved by a script into a cupboard in the tick it is let go, it starts where it was held | `character_mover_tests.a_character_is_never_let_go_where_it_does_not_fit`, `a_character_is_not_let_go_into_what_was_moved_in_the_same_tick`, `let_go_in_the_tick_a_script_moved_it_a_character_starts_where_it_was_held` |

| Else | Measured |
|---|---|
| Step and turn | at most 1.0000 m/s and 360.00 degrees/s; the player 3.000 degrees a tick (180/s) |
| Walk to a point | within 5 cm: 4.00 m in 61 ticks, 3.61 m in 56, 0.41 m in 12; it stays there with every action pressed |
| First-person eye | 1.1500 m above the feet, at most 53.7 mm a tick on the way |
| Third-person camera at the table | looks from 1.1500 m, at most 69.1 mm a tick; its arm keeps its 4.000 m, also before it has a view, with only an eye, and when the view is given back |

**Unchanged:** `headless_tests.reference_json_unchanged` (six files), the reference scenes, Third Person's recorded walk, and the three
packs, byte for byte those of `../m14-baseline/references.txt`.

**Broken on purpose:** 15 parts of the code, one at a time; each made at least one test fail (`logs/broken_on_purpose.txt`). In four
of the runs `a_horde_level_of_twenty_thousand_pieces_is_ready_in_time` failed as well: it asserts a time, on a PC other programs were using.

**Not measured:** how any of it looks. Nobody has seen a character sit yet; that is slice 1c.
