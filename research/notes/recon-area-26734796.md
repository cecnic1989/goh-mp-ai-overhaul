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

## First version, 2026-12-08

### What it is
- `mods/recon_area_module.hpp` (`goh::recon_area`), toggle button `recon_area` in slot 1,1 of the
  special panel (vanilla there: only `gc_cp_leave_unit`, condition "vehicle single"). Module switch
  `[modules] recon_area` (default on; nothing happens until the button is pressed).
- No area is drawn yet: the area is a circle round the middle of the selected men,
  `policy::radius_for(n)` = 8 m per man, 25 to 70 m. The parked ring marker is the later way to let
  the player place and size it. A move order + re-spread on arrival stands in for "recon move".
- Spots: `policy::spots` picks, one after another, the candidate farthest from the spots chosen so
  far (first: nearest the centre). Candidates: cover places of kinds 9-12 (bush, fold; weighted 1.6)
  and 48 open spots on a sunflower spiral; none closer than 8 m to another. Places behind something
  tall (6, 7) are not scouted from (a man there sees nothing): they are the refuge of a man in the
  open while an enemy is near (within 12 m of him, enemy farther than 30 m).
- A scout: `pending` -> `moving` (the game's MoveToCover to a hiding place within 3 m of the spot,
  else `s::move`) -> `hidden` (crouching in a hiding place, prone in the open, Hold Position, follow
  flag off). Enemy within 60 m (his own sensor subjects with a known position): prone; up again
  after 10 calm seconds. The player's command (`on_command`) makes him `travelling`; when every man
  of the group has been idle 1.5 s the group is planned again where it stands (`regroup`).
- Fire mode: Return Fire while scouting, the mode he had before when it ends. There is no setter
  function: the game's own command for the panel button stores the two bits (`0xB9A7FF`:
  `brain+0x398 = (old & ~0xC00) | mode << 10`, nothing else), and the speed setter `0x91BA00` is the
  same kind of plain store. `recon_area::set_fire_mode` (host, `tu_infantry.cpp`) does that store,
  only for the local player's men, only in single-player, only by his press of the button.
  AGENTS.md: "Do not silently overwrite human-player `brain+0x398` ... UI toggles (raw stores do
  not emit wire UI sync)": not silent (it is the button's stated effect, logged, restored) and no
  wire to sync in single-player. Owner to confirm this reading.
- `detail::seen_now`: how many scouts some enemy sees right now (the enemies' sensor subjects:
  hostile, visible bit 29, target `+0x18`). Logged as `RECON-SEEN` when it changes: the measure for
  every tuning step.

### In game
- Sandbags, no enemy (`r2.sh`): 8 men spread over a 64 m radius, fire=2; after a move order
  `RECON-ARRIVED` and a new spread; off: released, fire mode back.
- Winter wood (`marvie_ridge`): 178 cover places, all hiding ones of kind 6/7 (trees), no bush
  kinds offered there.
- Sandbags, ten enemy infantry walking in (`r3.sh`, assault at 75 s): all scouts down at once (the
  three passive riflemen of the scene are 70 m off); `seen_by_enemy` 0 -> peak 4 of 8 while the
  raiders cross the area -> back to 0-1; no scout lost. Before Hold Position was set reliably, men
  drifted 50 m after their leader.

### Open
- The area cannot be drawn (ring marker); no baseline number for the same scene without recon.
- Scouts crawl to far spots while an enemy is near: slow, and exposed in open ground.
- Not checked: whether return fire happens and what it does to being seen, bush kinds in a summer
  map, direct control, Fortify pressed on scouts, saving/loading, men killed, partial selections
  (the game hands over one man for a merged selection: his group only), vehicles nearby.
- `pressed`/`button_lit`/`take_presses`/the lone-leader expansion are copies of the Fortify
  module's: a shared piece would be better.

## Second pass, 2026-12-08 (not yet run in game unless stated)
- Owner: small recon squads cover a large part of the map, men far apart, the game's hiding places
  first, no ring: Recon on, then an ordinary right-click says where. Area now 30 m of radius a man
  (60 to 160 m), spots at least 20 m apart, hiding places weighted 2.5.
- Seen in game: with that area 8 men spread to the map edge of the bootcamp scene (x = +-1400).
- `RECON-KINDS` (seen in game): the cover search returns kinds 1-8 only; no bush or terrain kinds on
  any of the four test maps. The survey now also takes scene entities whose name contains `bush`
  (untested).
- After review: only the men the player commanded get new spots (round where they stopped); Return
  Fire and Hold Position are given once and a later choice of the player's stands; one `settle`
  for every way of ending up somewhere; a traveller is waited for two minutes at most.
- Not restored: a scene change or a load during recon leaves Return Fire / Hold Position on the men.

## Tactical move, 2026-12-08 (seen in game, bootcamp scene)
Owner: no ring for recon, "a right click is enough"; the move itself should be tactical ("taking
advantage of cover and moving"); agreed to the mod routing the scouts in place of the squad's walk.
- Hiding places: the cover search offers kinds 1-8 only (`RECON-KINDS` on four maps; no bush or
  terrain kinds), so `recon_area::survey` (host) lists the scene entities whose name contains `bush`
  (`point-bush_02` ...; 514 in the bootcamp scene). Read once a scene into `detail::hides`.
- Destination of the player's move: `group = brain+0x100`, floats at `group+0x144` (x) and `+0x148`
  (y). Three clicks, three matches with where the squad arrived. Read 0.3 s after `on_command`.
- Routing (`regroup`, top): the commanded men with one destination get spots round it at once
  (`assign(..., round)`), state `pending` with `takeover`. The squad's own walk is ended per man with
  the game's set-order function `0x91DB30(brain, 0)` (it stops and deletes the current order unless
  flag `0x1000000` of `brain+0x39C` is up) plus follow flag off; `keeps_place` is true in every
  state but `travelling`, or the squad logic walks the men on (seen: 88 clears instead of 12).
- Bounds: with an enemy known within 150 m in the last 60 s a man goes to the hide that gains most
  ground towards his spot, 10 to 40 m off (none: 30 m across the open), sits 2-4 s, goes on. An
  enemy within 60 m while walking: his order ends, a hide within 15 m if no enemy within 30 m,
  else prone; on when calm (10 s); after 45 s there he is settled until calm.
- Map edge: a walk to a point beyond the playable ground ends on the edge in line with the goal;
  `learn_edge` keeps the bound and later spots, hides and waypoints stay inside.
- Runs (scratchpad `r5.sh <run> <threat> <start> <flag> <x> <y> <wait> <delay>`, `r2.sh`): no
  enemy: 8 of 8 in a bush after the spread and again after a right-click; off releases all, modes
  back. Ten raiders crossing: `seen_by_enemy` peaks 3-4 of 8 during the first spread, 0-1 once
  settled; three bounds, two sits, two "stops on his way" in one run.
- Open: nobody has looked at a scout in his bush on screen (the men are off camera; he stops about
  2.5 m from the bush's origin); bushes only (no folds, crops, tall grass); other maps; whether the
  set-order call is felt by other modules' own orders; routes do not avoid the enemy's side; the
  first spread at the press is not bounded when no enemy is known yet; saves.

## Breaking contact, 2026-12-08
- Owner asked what happens when a scout meets an enemy and they engage. Before: Return Fire and
  Hold Position, nothing else. Now: the sweep of the enemies' sightings (`seen_now`, once a second)
  marks a scout an enemy within 50 m sees (`spotted`, `spotter`); in `hidden` he then moves once per
  alarm to the nearest free hide at least 10 m farther from that enemy, within 40 m (`away_hide`),
  upright, as a refuge (back to his spot when calm). Skipped on Open Fire.
- Seen in game (`r6.sh`, ten raiders through the area): one fall-back of 34 m; `seen_by_enemy`
  0-1 for most of four minutes, peaks 2-3.
- Open: a scout seen while walking or with no hide behind him only lies down; no warning to the
  others; no smoke; being fired on from beyond 50 m is not a trigger; whether return fire happens
  was not looked at.

### Review of break-contact (second reader, 2026-12-08) and what changed
- Found: a scout seen by an enemy he had not seen himself (`spotted` without `alarmed`) walked straight
  back to his spot on arrival, and `broke` then stayed set (no more fall-backs). A scout whose alarm
  ended after 10 s walked back to the enemy that had seen him, and again.
- Now: a fresh `spotted` is an alarm; after a fall-back the calm needed is `away_seconds` (45 s); the
  second fall-back of one posting (`breaks_most`) makes the bush he fell back to his spot. The spotter
  is the nearest enemy that sees him within 50 m (was: the last one iterated); dead men do not count.
- Movement mode: `player_mode` is set when the mode at his place differs from the one the module gave;
  from then on the module neither lifts nor gives Hold Position for him. A failed move order gives
  Hold again.
- Not changed: he gets up and runs also with the spotter very close; a scout behind shielding cover
  leaves it for a bush; the fall-back bush is judged against one enemy only; `taken()` knows other
  scouts' goals, not the spots they still walk to.

### Recon and Fortify on the same men (`rf.sh`, 2026-12-08)
- Recon then Fortify: all 8 scouts released ("in a Fortify position"), the defence takes them.
- Fortify then Recon did nothing (the scouts were released again at once, the men stayed fortified).
  Now the Recon press ends the defence for those men first (`leave_fortify` = the defence's
  `on_command`): 8 posts released as for a player's order, 8 scouts sent. The newer button wins.
- Also seen: with raiders arriving after the spread (`r6.sh rb3 assault 130 noenemy`) one scout fell
  back, stayed away 57 s and returned; 8 of 8 alive. Pressed in a firefight (enemy within 60 m at the
  press) the men go to ground where they are and only some move off: nothing done about that.

### Two groups on one ground, and fire from further off (2026-12-08)
- `two.sh tw4 recon`: 15 scouts of two presses, all hidden, each his own spot; one pair of different
  groups 5 m apart, by the re-pick of a spot that could not be reached (`nearest_hide`). The re-pick
  now keeps `apart` from other scouts' spots when it can (`crowds`).
- An enemy that has the scout as its target (brain+0x3b8 is the sighting of him) counts as having seen
  him out to `engaged_within` (150 m), not only within 50 m. Two runs of `r6.sh assault 130 noenemy`:
  8 of 8 alive both times, one fall-back each, `seen_by_enemy` peaks 2 (3 before).
- Owner: keep spacing between squads in mind for the tactical attack move with several squads (later).

### A scout looked at on screen (2026-12-08)
- Tooling: `DT_LOOK="x,y[,dist]"` with `cam2` makes the sandbox's one camera cut come at START and look
  at that point (`local-work/defend_threat.py`); `rv.sh <run> x y dist` runs a two-man recon and shoots
  at 125/150/185 s. The cut shows up some 20 s after START on the wall clock.
- Seen: the scout stood upright-crouched 2.5 m in front of his bush, in the open. Cause: arrival was
  "within 2.5 m", checked while he still walked, and `settle` ends his order there. Now: within 0.8 m,
  or within 2.5 m once his walk has ended. Seen after: crouched inside the bush, 0.8 m from its origin.
  Village again 11 of 12 in bushes.

### Saves, and ground without bushes (2026-12-08)
- Save made 60 s into a recon (8 scouts spread), loaded from the main menu and again from inside the
  mission: loads, no fault. The module's state is not in the save: the men come back on Return Fire and
  Hold Position, where they were, and the button is not lit. Pressing Recon takes them up again
  (new spots round their middle); switching it off then "restores" Return Fire / Hold, the modes they
  had at that press. What they had before the first press is lost with the load.
- Harness only: loading a save in a session the harness auto-started (`auto_mission`) ends in the game's
  "must be single instance" exception (eGUI_PageScene.cpp:42, `gui:pm:activate(page_launcher_
  singleplayer)`). Not so when the game is started to its menu (`local-work/menu_start.ps1`) and the
  save loaded from there, so not something a player meets.
- No bushes (a test build with the hide list emptied, not committed; `r6.sh nb1 assault 130 noenemy`):
  8 open spots, the men lie there; 8 of 8 alive, `seen_by_enemy` 0-2, no fall-back (there is no bush to
  fall back to). On this small map five of the eight spots lay beyond the edge and the men stopped on it.

### Stance, sightings, the terrain's edge, and the second review of the day (2026-12-08)
- Owner: "Does being prone in the bushes reduce the chance of being seen?" The game's rule
  (`gamelogic.pak: set/vision/spotting.inc`, `spot_human`, metres times the global radius factor,
  now 1): stand 100, squat 100, crawl 50, moving or still; with the stealth skill, still: 50 / 50 / 25,
  crawling 30. "In cover" has the same numbers. Once spotted a man stays so to 100 m until the line of
  sight breaks. Scoped rifles firing: 100. So squatting buys nothing and lying halves the distance.
  `policy::bush_prone = true`: a scout lies in his bush from the start (was: crouch when calm).
- New log line `RECON-SIGHTED man from=<m> state in_bush prone crouched aimed` at each new sighting by
  an enemy. Runs of `r6.sh assault 130 noenemy`: no scout in a bush was sighted in the forced-crouch
  runs (2) nor in the prone run (1); one in a bush at 19 m in an earlier run; the man who lay in the
  open on the map edge was sighted at 45 to 52 m every time, which is the 50 m rule.
- Terrain rectangle: `scene+0x18` terrain, `+0x34/+0x38` origin offsets, level `[terrain+0x58][0]`:
  cell size at `+0`, cell counts at `+0x18/+0x1C` (bootcamp x -2055..2055 y -5955..6255; fall_gelb
  +-6045; marvie +-7005). Now the outer bound of `inside` (5 m in), logged as `RECON-TERRAIN`. The
  bootcamp mission's playable edge (x +-1400) is smaller than the terrain: a mission clip, still learnt
  by `learn_edge`. A spot that cannot be reached is re-picked within `respot_within` 60 m (was 30).
- Second review (six commits of the day): fixed: `player_mode` now also holds on the walk back and at
  release, and is no longer reset by a re-route; Recon pressed on fortified men ends the defence the
  way its own second press does (`stood_down`: place remembered, the defence's Hold lifted at once so
  the recon reads the mode from before the defence); a man who hid where he was because something
  else held him (a work in progress, a seat in a house) goes on to his spot when he is free
  (`busy_wait`); no more than `breaks_stop` 4 fall-backs in one posting. Not changed: the adopted
  fall-back bush is not checked against other scouts' spots at 20 m.

### Crawling bounds (2026-12-08)
- A man sent off lying crawls his order (seen: 33 m in 32 s, 59 m in 59 s; about 1 m/s). By the
  spotting rule a crawling man is seen from 50 m, a walking one from 100 m.
- `sneak_within` 120 m: a scout who knows of an enemy within that crawls the stretch he is sent on (a
  bound, or the rest of his way when it is under `hop_from` 45 m); otherwise he goes on his feet. A long
  walk in one piece is never crawled. Notes "crawling a bound" / "crawling to his spot".
- `r6.sh sn1 assault 40 noenemy` (raiders set off while the scouts still move out): 5 crawled
  stretches, 8 of 8 alive, `seen_by_enemy` 0-1 with one peak of 2. Sightings while on the move came
  from 78 to 105 m (men on their feet, or still marked from an earlier sighting: once spotted a man
  stays so to 100 m until the line of sight breaks).

### A bush he cannot reach, and small review leftovers (2026-12-08)
- Seen in every `r6` run: man 33372's first spot lay beyond the mission's edge (x 1400), the re-pick
  took the nearest bush, which lay beyond it too (1453 1931), and he ended lying in the open on the
  edge, where raiders sighted him from 41 to 52 m each run. Now each walk that stops short bars its
  direction (`Scout::barred`, up to 3): the re-pick leaves out bushes within 60 degrees of a barred
  way. Run `ed2`: 8 of 8 "in his place, hidden" (he took a bush at (980 2750) inland).
- The fall-back bush becomes his spot only when no other scout's spot is within `apart` 20 m.
- A movement mode other than the one given counts as the player's only after 3 s (`mode_differs`).
  Checked with a click on the game's Hold Position button (2418,1298, main orders panel) on settled
  scouts (`md.sh`): the two men in the selection got the note 4 s later and kept their mode at Off.
- The note for a prone scout getting up for the player's own order now reads "the player's order: up".
