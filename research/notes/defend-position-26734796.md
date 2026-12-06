# Defend position (build 26734796)

Player-only command, single-player. Needs the optional companion file mod built by
`filemod/build_filemod.ps1` (it adds the two buttons and the marker entities; the DLL alone does nothing
here). Module `mods/defend_position_module.hpp`, toggle `defend_position`, stats `defend_posts`,
`defend_moves`. Offline fixture `research/tests/test_defend_position_26734796.cpp`; file-mod checks in
`research/tests/test_filemod.py`.

## Input: the marker entity
- The buttons install entity `defend_line` or `defend_zone`. The module finds new ones in the scene's
  entity vector by name (`entity+0xF0`). Markers already present at the first scan of a scene (after a
  load) are old orders and are only remembered.
- Position `entity+0x74`. Direction: 3x3 rotation at `entity+0x50`, yaw = atan2(m[1], m[0]); with the
  action's `Rotation -90` the entity's +X axis points along the placing drag.
- Drag length: not in the transform. `entity+0x5A8` points to the world bounding box of the placement
  Volume (min `+0x08`, max `+0x14`), a `{Box 4 364 364}`. scale = (width / (|cos yaw| + |sin yaw|) - 20) / 364;
  one unit of scale is the action's `ScaleFromSize` in metres (line 10, ring 5). Measured against
  click-markers at both ends of five drags: within 0.2%. A plain click reads scale 1 and yaw -90.

## Who placed it
Selecting men moves them into one shared group (`brain+0x100`); native `0x91B190(brain)` is true for one
man of the selection. The placers are the local player's live humans (`brain+0x398 & 3 == 1`) whose
`brain+0x100` equals a flagged man's.

## Behaviour
- Fighters get spots spread evenly along the line or around the ring (a clicked ring widens to keep 3 m
  of perimeter a man); medics stand 8 m behind the line's middle or at the ring's centre. The nearest
  free man takes each spot.
- Each man looks for cover within 6 m of his spot (the tactical-infantry cover search, `0x8B54A0` /
  `0x8B57F0`), preferring cover that screens him (`0x8BB590`) from the enemy his group is engaging
  (`brain+0x3B8`, position `+0x28`), or, with none known, from a point 60 m out on the side away from
  where the men came from. Places within 2 m of another man's goal are skipped. He is sent with the
  game's own MoveToCover order (`0x8E2770`); with no cover, a plain move to the spot.
- While he holds, the squad follow flag (`brain+0x39C` bit 9) is cleared with native `0x91B360(brain, 0)`
  so that formation logic does not call him back. A man found more than 4 m from his post with a free
  order slot is sent back (three times at most).
- Release: a man away from his post under an order that is neither ours nor one of this mod's own
  errands (asked of the actor coordinator) has been given a new order by
  the player and loses his post. Measured: a group move order sets neither `brain+0x39C` bit 28 nor the
  squad waypoint (`group+0x1C8`), so those cannot be used as the signal.
- Men under Direct Control, inhibited, downed or otherwise failing `ai_support::autonomous` are never
  ordered.

## Known limit: men in contact do not stay
Measured in the sandbox. With no enemy known, the men reach their cover and hold (45 s checked, then
released by a player move order). When the selected men are already engaging an enemy, the game's own
squad battle logic gives them further MoveToCover (`vt 0x1109C60`) and move (`vt 0x110C810`) orders
within seconds of arriving and walks them forward in a row; the module sees an order that is not ours
and releases the post. The game's Hold Position movement mode (`brain+0x398` bits 12..13 = 1) is the
likely fix; its native setter is mapped only for build 25492057 (O-MOVE-MODE, `0x903140`) and raw writes
to `brain+0x398` are forbidden (AGENTS.md). Until then the player can set Hold Position by hand (untested).

## Coordinator
The module is provider `Module::defend_position`, priority 25: tactical-infantry moves, pursuit and
movement recovery leave a posted man alone; errands at 28 and above (scavenge, resupply, recrew,
logistics, medic, smoke, grenades) may take him, and the module then waits for him instead of
releasing the post.

## Not done yet
Roles other than the medic (machine gun, sniper, anti-tank), facing and stance in the open, removal of the
marker once the order is taken, a second rank when a line is too short for the men, holding against the
squad's battle logic (above), sharing cover claims with tactical infantry, an offline fixture for
`placers`/`assign`, a live scenario with telemetry grading, the unload summary line.
