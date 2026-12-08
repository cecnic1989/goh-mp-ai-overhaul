# Recon area (build 26734796): groundwork

Owner's brief, 2026-12-08: "recon area which puts units in return fire only and starts hiding in
bushes and explores area as much as possible given the size, where they move from cover / hiding
spot to hiding spot (prone if enemies are nearby) so they don't get spotted. It should be similar to
attack move but recon move ... not get spotted but find good spots to hide and spread out as much as
possible for maximum recon coverage ... they can move upright but if enemies are nearby they can
prone or go to a hiding spot like a bush until the enemy is gone, or move safely to the next hiding
area."

## What exists (survey of the repo, 2026-12-08)

### Picking an area
- `mods/area_marker.hpp` (namespace `goh::area_marker`, parked, test
  `research/tests/test_area_marker_26734796.cpp`): `scan(w, found)` finds new `defend_zone` marker
  entities (name at `entity+0xF0`), position `+0x74`, yaw from the 3x3 at `+0x50`, `drag_scale`
  from the placement volume (`+0x5A8`), radius 5 m x scale; `placers(w)` = the user humans whose
  group has a man for whom `0x91B190(brain)` is true.
- `filemod/src/area_marker/` (not built): `fortify.append.set` macro `defend_marker`
  (`{Cursor "barricade"}{Button}{Entity}{Rotation -90}{AbleRotate}{ScaleFromSize 5}`),
  `defend_zone.def` (decal `selection_circle.ebm`, `{Volume "placement_size" {Box 4 200 200}}`).
  Revival: append to vanilla `interface/action/fortify.set`; ship the `.def` + a copy of
  `medic_zone.mdl` under `entity/service/pointer/`; add the action to the `fortification` preset in
  `set/breed/presets/perks/skills.inc`; add a panel slot. Commit `7b3e370` has a build script that
  did all four. Never reuse `medic_tent` props/extender. Macro parameter `size` breaks the action;
  `metres` works.
- Open on the marker: removal after use, a stale pointer at 512 markers, decal does not turn with
  the drag, border too thick.
- Nothing known about cursor modes / attack-ground point picking.

### A second button
- `filemod/src/<name>.set` = `{action {NotifySelect} {button "<name>"} {Key "actions/<name>"}}`;
  `build_filemod.ps1` `$buttons` (Name, Slot, Anchor) patches `set/panel_control/right_special.set`;
  texts in `filemod/src/goh_ai_defend.pot` (`actionbar/<name>`, `/usage`, `options/keys/actions/..`);
  icon `filemod/make_icon.ps1 -Name <name>`; `research/tests/test_filemod.py` `BUTTONS`.
- Infantry have two free special-panel slots: 1,1 and 2,2 (CLAUDE.md); 2,2 is Fortify, 1,1 holds a
  vehicle-only button.
- DLL: hooks `pressed` `0xB7E7B0`, `button_update` `0xB5EB00`, `commanded` `0x91B620` in
  `tactical_infantry_module.hpp`; single function-pointer slots wired in `tu_infantry.cpp:163-174`:
  a second feature dispatches inside those lambdas.

### Fire mode
- `brain+0x398`: bits 10-11 fire_mode (open 0 / hold 1 / return 2), 12-13 move_mode, 14 speed.
- No fire-mode setter known for this build. Movement-mode setter `0x91B980(brain, mode)`, speed
  setter `0x91BA00`. AGENTS.md: "Do not silently overwrite human-player `brain+0x398`
  (`fire_mode`/`move_mode`) UI toggles (raw stores do not emit wire UI sync)."
- Return fire: firing permitted when mode 0, or mode 2 and `+0x39C` bit 18.

### Moving and stance
- `ai_support::move(actor, goal, Permit, OrderRef&)`; `attach` for game-made orders; posture through
  the chassis setter (`stand_up` 0, `go_prone` 1, `crouch` 2).
- MovementChange factory `0x90ABF0(type, mode, wait)`: type normal 0 / crawl 1 / squat 2; mode slow 0,
  normal 1, fast 2, walk 3, bow 4, assault 5, sneak 6, spot 7. `tactical_infantry_module.hpp:823`
  `issue()` chains MovementChange + MoveToCover/MoveTask. Crawl + sneak untried here.

### Cover and concealment
- `tactical_infantry::defend_places(w, actor, centre, radius, each)` (native Search `0x8B57F0`),
  `defend_cover_order(...)` returns a MoveToCover order; wrappers `survey`, `at_cover`, `place_of`
  in `tu_infantry.cpp`.
- Kinds: 1-3 corners, 4 snipe_cover, 5 squat_lie, 6 hide_stand, 7 hide_squat (behind something
  tall: sees nothing), 8 open_lie, 9/10/11 bush_stand/squat/lie, 12 terrain_lie. Bushes 9-11 and
  folds 12 are the concealment kinds.
- Spotting (old-build map): still, crouched/prone, not firing, in cover all lower detection; rules in
  `set/vision/*.set`. No "am I seen" API; per-player observer count at target `+0xBF8` (old RVAs).

### Enemies
- `ai_support::hostile_near(w, observer, point, radius)`, `visible_near_point`, `danger(...)`;
  sensor subjects `[actor+0xDD0]+0x280` (`+0x10` bit 28 position known, 29 visible now; `+0x28`
  position); `detail::engaged_subject`, `detail::fighting`.

### View
- `defend_position::view(w, scout, at, dir)` ray mask; `ai_support::ground`.

### Test tooling
- `local-work/defend_threat.py <base> <threat> <where> [start_s] [flags]`; where: bags, field,
  house, hill, village, wood.
