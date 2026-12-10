# Defend position (build 26734796)

Player-only command, single-player. Needs the optional companion file mod built by
`filemod/build_filemod.ps1` (it adds the button and the marker entity; the DLL alone does nothing
here). Module `mods/defend_position_module.hpp`, toggle `defend_position`, stats `defend_posts`,
`defend_moves`. Offline fixture `research/tests/test_defend_position_26734796.cpp`; file-mod checks in
`research/tests/test_filemod.py`.

## Current design (2026-12-07). Sections further down that disagree are history.
One button, "Fortify position" (special panel slot 2,2, action `defend_position`; the code keeps the
name "defend"): the selected men fortify the ground they stand on. A toggle: pressed again for men
who are all defending, it ends their defence.

### The button and the toggle (owner, 2026-12-07: "toggle from current positions instead of a circle and range")
- The action is a file of its own, `interface/action/defend_position.set`: `{NotifySelect}`,
  `{button}`, `{Key}`, nothing else. Any `.set` there that is not `fortify` becomes a plain
  `Interface::Action::eCustom` (0x890 bytes, ctor `0xB7D910`, vtable `0x1143650`), named after the file
  (name object at `action+0x400`, its text an inline string at `action+0x440`, size `+0x450`).
- A press of a `{NotifySelect}` action's button: `0xB1B130(controller=[0x15CBF08], action)` stores the
  action at `controller+0x3F8` and sends an `Interface::eControl` command; its handler `0xB9B4C0` calls
  slot 19 of the action, for eCustom `0xB7E7B0(action, std::vector<actor*>* selection)`. The game
  runs the action's `{instant}` list there, for a lone able actor only. Without `{NotifySelect}` a
  press only arms the action.
- The DLL detours `0xB7E7B0` (`tactical_infantry::pressed`; the function sits in nine vtables, so the
  action is told by its name). For our action the game's handler is skipped and the button is put back
  as the game does after an instant action that ran: `0xB1B330(controller, action)`; left armed, a
  ground click would give the men an empty custom order. Seen in game: one call a press, the reset works.
- The vector holds ONE actor when several men are selected (sixteen selected, one handed over): the
  game merges a selection into one temporary squad and lists only its leader. Static study: the
  selection is `sel = [controller+0xD8]` (`SceneEditor::eSelectionActor`, vtable `0x1134538`), entries
  of 0x10 bytes at `sel+8..+0x10`, the actor first; the game's own helpers expand a lone leader
  (`0x91B2E0`) to his group's members (`[brain+0x100]+0x80..+0x88`, leader `+0xA8`, filter `0x947880`)
  in `0xB90C40`. The DLL takes the player's soldiers sharing his `brain+0x100`, which is that group.
- The group is capped at 12 by the game: a man is added (`0x949100`) only while it has fewer (four
  sites, `0xB1AA91`, `0xB1ABD2`, `0xB1ACCC`, `0xB1AEE3`). So of sixteen selected men twelve get any
  order, a plain move included (seen in game), and Fortify takes the same twelve.
- The press is kept (men as identities) and answered on the simulation thread at the next tick
  (`take_presses`, `detail::toggle`). Which thread the game's handler runs on is not known.
- Centre: the mean position of the men. Area: `policy::area_radius` (118 m2 a man: 17.3 m for eight).
  Front: the sum of the men's headings (`actor+0x50`, their own +X axis; spawned with yaw 90 they
  read (0 1)); under 0.35 of its full length there is no front and the defence is all-round
  (`policy::common_facing`). The enemy the men are engaging no longer sets the front (owner: "the way
  the squad is already facing").
- A man already at a cover place the plan would use (within 1.2 m; screened from the threat, no bare
  hiding place outdoors: hook `at_cover`, the survey's own test) KEEPS HIS PLACE (owner, 2026-12-07,
  for men put in cover with the game's right-click drag). His post has `stays`: no order, no other
  cover looked for, "stays in his cover" in the log, then holding like the rest. `policy::plan` takes
  those places first (`held`): the others keep 5 m / the plan's spacing from them and stay behind the
  foremost of them. Seen in game (sandbag scene, after a right-drag at the bags): `stayed=1`, that man
  got no order and was in position where he stood; the other seven were each placed once. The game's
  drag itself put only one man at the bags (it is a formation order), so more than one kept man is
  untested. The first test, with "any cover place" as the rule, kept men standing in a wheat field.
- The press ends the defence when MORE THAN HALF of the men are defending (a man down or sent off since
  must not turn the press into a new defence). The press is ignored by the DLL when the module is off.
- Switched off: the man stands up, is taken off Hold Position if he is on it (also when he was on it
  before the defence: not told apart) and his post ends.
- On/off look (owner's wish; built 2026-12-07): the button shows pressed in while the selected men
  are defending. `PanelControl::eCommand::update` (`0xB5EB00`, one argument) shows a button pressed in
  while its action (`button+0x68`) is the armed one (`controller+0x3F8`): it compares the widget's
  (`button+8`) checked byte `+0x178`, writes it and calls the widget's `vt+0x248`, between two calls
  of `vt+0x40` with bit 0x10 of `widget+0x48` set, then cleared. The DLL detours it
  (`tactical_infantry::button_update`, hook 19 there, 83 in all) and after the game's own update does
  the same with 1 when `defend_position::button_lit` says so: the first actor of the selection
  (`[[controller+0xD8]+8]`) is in the list of defending men's ids, which the tick publishes as atomics
  (the update runs on the interface side). A press sets the look it will lead to at once
  (`pressed_for`). Off needs nothing: the game's own update writes 0. Seen in game: plate brighter
  while on (mean 153 against 124 off), back after the second press; a button last clicked keeps a
  lighter frame of the game's own (143) until the cursor really moves. Not checked: how soon the look
  follows a defence ended by a move order (it changes at the button's next update).
- Not used: the panel's `{condition}` words are a fixed list (evaluator `0xB5A7A0`; unknown words pass).
- First run (sandbag scene, eight men, facing the bags): 35 cover places, four men behind the bags
  5 m apart, four in the open behind them, three foxholes after a minute; second press: `DEFEND-END
  men=8`, all eight released in the same tick.

### Vantage points, step 1 (2026-12-07; owner: "best vantage points", "top of the hill")
- A spot's view is now a worth, not pass/fail: rays to 40, 80, 120 and 200 m along three directions
  (straight to the front and 0.5 rad to either side), one bit each from the host's `view`;
  `policy::view_worth` = 0 unless two of the first three ranges straight ahead are clear (the old
  rule), else the sum of the ranges seen in units of 40 m (33 at most).
- `policy::plan`: men in the open take the free spot with the highest worth first (the one nearer the
  centre among equals). With no cover, the plain even spread is kept only when its worst spot is worth
  three quarters of the best spot around.
- `assign`: while men in the open would see nothing, the plan is made again with the AREA grown 1.5
  and 2 times (to 40 m from the centre at most, `vantage_most`); a wider plan is taken when it leaves
  fewer men blind, or as many and more in cover.
- Ridge scene, eight men behind a crest, before: 4 of 35 spots saw, two men on them, `blind=4`.
  After: area 26 m, 72 spots asked, 19 see (worth 11 to 33), six men in the open on spots worth
  11 to 33, `blind=0`; two men in cover as before.
- After review (same day): the rows behind the cover line are rated with the spread (one candidate
  list a pass, each spot asked once); in a grown area a spot inside the men's own ground is kept while
  it is worth three quarters of the best further out (`core`); a ray whose far end is off the map or
  over water counts for the must-see rule only, not towards the worth; the view cache holds 2048
  spots. The button look: the press's look is set under the queue's lock; the widget's update
  bracket is closed only when the hook opened it. Open: the look follows the first selected man,
  the press the majority of his group; no offline test for the look.
- Not done: height itself is not rated (only what is seen); the wood scene was not re-run.

### Vantage points, step 2: cover rated for view, and who leaves cover (2026-12-07; owner: "if the
### units find a better position / vantage point it can move there")
- Cover a man fires over or through is rated like a spot in the open, from a point 2.5 m beyond the
  place towards the enemy (`cover_view_ahead`; `Place::worth`, -1 = not rated). Rated kinds: 4, 5, 8,
  9, 10. Kind 4 is not only a house window: `sandbag_structured_straight` offers kind 4 places (firing
  slots) in a second row 0.6 m from its kind 5 places. Corners (1/2/3) and hiding places (6/7) are not
  rated: the ray would start inside their building.
- `policy::plan`, cover: still the nearest free place first, but a rated place is passed over while one
  is free that is not rated or is worth three quarters of the best rated one. Blind cover (worth 0)
  is taken last, and is still taken before a man lies in the open.
- `policy::worth_moving`: the machine gunner and the sniper do not take, and do not keep, rated cover
  when a free spot in the plan is worth twice as much and at least three quarters of the best a spot
  can be (24.75 of 33). Same rule at the press for a man kept in cover (his own place is rated by its
  kind; `at_cover` now returns the kind) and for the specialists' pick. Everyone else keeps cover.
  The cover left is free for another man. Log: `moved=` in DEFEND-ASSIGN counts kept men who left.
- Checked in game: sandbags on flat ground (all bags rated 0 there: something stands 80 to 120 m
  straight ahead; placement as before, 4 in cover, best open spot 20, nobody leaves). Ridge with
  sandbags on the reverse slope (`defend_threat.py ... hill ... bagsnorth`): 6 men at the bags and an
  object behind, all rated 0; the machine gunner on a crest spot worth 25; the sniper stays (the spot
  left was worth 11); second press there: `stayed=6 moved=0`. Plain ridge: machine gunner and sniper
  on the crest instead of the blind cover 17 m behind.
- Not checked in game: a kept machine gunner leaving his cover (the same code path as the pick, with
  his own place); a choice between cover places with different views (offline test only).
- After review (same day): the probe point lies square to the cover's own edge on the enemy's side
  (`Place::through`, from the descriptor's edge ends at +0x38 and +0x40; measured: world coordinates,
  the sandbag edge 70 units long, 7 to 19 units in front of its places), no longer along the squad's
  front; the rays still run towards the enemy. Kinds 11 and 12 are rated too (from the catalog, not
  seen in a search yet). Kept men choose in claim order (machine gun first). A kept man who is sent to
  a better spot and cannot take the order within 3 s keeps his cover (`Post::kept`) and is not
  released. Open spots carry their worth in `Planned::worth` (set in `assign`). The view cache holds
  4096. Cost: about 70 spots (12 rays each) are rated within 7 ms by the log's clock; a village press
  is not measured yet.
- Older weaknesses the same review found, fixed (2026-12-07): a man digs or puts up the tent only
  when no man of his defence is engaging an enemy and no man was lost near his place (before: only
  shells and armour were asked); a man who was on Hold Position before the defence stays on it when
  the defence is switched off (`Post::held_before`; before: every man was put on free movement); a
  man taken by one of the mod's errands on his way to his place stays a member and is sent there
  afterwards (before: released). Not reproduced in game; the sandbag on/off run is unchanged (3
  foxholes, clean switch-off).
- OWNER 2026-12-07 late: "I'm fine repositioning guys esp if they're a sniper, machine gunner, AT and
  medic". Built:
  - Blind cover (rated 0) is no longer taken in the plan's cover pass. It is taken after every spot
    in the open that sees and before a man lies blind in the open (`blind_cover` in `policy::plan`).
    `assign` counts a man behind blind cover as blind, so the area grows for him as for a man in the
    open.
  - Cover is blind only when no ray straight ahead is clear at any range (`policy::cover_view`);
    otherwise its worth is the plain sum. Reason: the flat sandbags see 40 m and 200 m but not the dip
    at 80 to 120 m, the open-ground rule (`view_worth`) calls that 0, and the men would have left
    good sandbags. The cache now holds the ray mask, not the worth.
  - `worth_moving` covers the anti-tank man too. To machine gunner, anti-tank man and sniper blind
    cover does not count as cover in the pick (`counts_as_cover`).
  - A medic in cover forward of the middle is not kept (`keeps_cover`): he picks with the rest.
  - In game: ridge with sandbags on the reverse slope: 7 men on crest spots, 1 behind a bag that
    sees (before: 6 behind blind bags). Second press from there: `stayed=1 moved=1` (a kept man sent
    on). Flat sandbags: 4 in cover, 4 behind, as before. Plain ridge: 7 on the crest, the medic in
    cover behind.
  - After review: a man who keeps blind cover no longer counts as blind for growing the area (no
    plan changes his place); cover forward of the middle is no cover to the medic in the pick either,
    so he cannot choose back the place he was released from. Left as it is: blind cover taken late
    needs only the 5 m cover spacing to the men in the open, and a man in the open may lie in front
    of it (the man behind it sees nothing to the front anyway).
- Open: a man lying on a good open spot is not kept at a second press, so off and on reshuffles the
  men in the open.

### Vantage points, step 3: upstairs windows (2026-12-07)
- OWNER 2026-12-07 late: "we should be garrisoning buildings with good positions and vantage if this
  button got clicked in a town". So at the press the machine gunner, the sniper, the anti-tank man
  and then the riflemen (`garrison`) each take a free window on an upper floor within 20 m of the
  squad's middle that looks towards the enemy: the sniper the highest, the others the nearest. The
  submachine gunners and the medic stay on the ground (my choice: doors and approaches, and the
  medic within reach of every man). Up to 32 windows are looked at. Host
  hooks in `tu_infantry.cpp`: `windows` lists them, `window_order` builds the game's Board order
  (`fn.board_order(piece, seat, 0)`), the module attaches it like a cover order (`cover_job`).
- Found by walking the scene's entities: a wall piece has a link node with a parent (+0x560, +0x08)
  and a placer whose seats are its windows. New measurement: the seat bone's matrix is at +0xA8,
  position at +0xCC; its X axis points OUT of the window (dutch_mod07: east wall (1 0 0), north wall
  (0 -1 0), south-facing wing (0 1 0)). A window counts when X . facing >= 0.5 and it is 2.5 m or
  more above the ground under it. All-round: any side.
- The man also gets a spot of the plan (one nobody took): if the order cannot be built, or the walk
  is cut short, he goes there instead (`Post::upstairs`, one try).
- In a window he is not `s::autonomous` (bit 28), so the defence orders him nothing more: no Hold
  Position, no ducking, no digging. He is a member (`holding`) while he is within 6 m of the
  window in plan view.
- A man already in an upstairs window at the press is kept (`stays`), like a man in cover.
- Checked in game (dutch_mod07 16 m from the squads, `defend_threat.py house none bags 900 noenemy
  housenear`): machine gunner to (263 272) on the first upper floor, sniper to the same window one
  floor up, both `holding` within 30 s; the other six in cover around the house. Second press: both
  released and they stay upstairs. Third press: kept upstairs, `holding`. A move order: both come
  down (z 25) and are released.
- Garrison run (same scene, 8 men selected): 5 men in the house's 5 enemy-facing upstairs windows
  (two floors), 2 submachine gunners and the medic in ground cover; off: all released, the five stay
  upstairs; on again: the five `stays in his cover`, the three on the ground placed anew; move order:
  everyone released and down.
- After review: only a man with a free order slot is picked for a window (one the game's cover order
  holds keeps his cover); a man whose order into the house ended without seating him goes to his
  spare spot (`Post::aloft`, `seated`); a window post claims no ground cover place under it; the
  wall-piece test checks the two pointers before reading through them.
- Not checked: under fire; a damaged or destroyed wall piece; a house rotated off the axes (the
  rule uses the bone's own axis, so it should hold); other house models; whether the squad's follow
  logic ever pulls a man out of a window.

### The gesture and the ring (no longer Fortify's input; parked in `mods/area_marker.hpp` and
### `filemod/src/area_marker/` for a later order that sends men somewhere)
- Press at the centre and drag: the ring grows with its edge under the cursor and stays that size. The
  drag direction is where the enemy is expected. A plain click places the 5 m ring; size and direction
  are then worked out by the DLL (area by headcount, 14 m2 a man; direction = the enemy the men are
  engaging, else away from where they came from).
- Two rules size the ring, and they must be made to agree. The PLACED marker gets scale = drag in metres
  / `ScaleFromSize` (5; the ring decal is 5 m at scale 1; a short drag gives a scale below 1). The
  PREVIEW drawn during the drag is scaled by the game from the marker's placement Volume instead.
  Measured with box sides 91, 200 and 300: preview size = 200 / side x placed size. So `{Box 4 200 200}`
  makes them the same ring. The vanilla medic zone has 364 and grows on release ("it expands twice").
- The DLL reads the scale from the world bounding box of that Volume (`entity+0x5A8`, min `+0x08`, max
  `+0x14`): scale = (width / (|cos yaw| + |sin yaw|) - 20) / 200. Checked against click markers at both
  ends of four drags: within 1 percent. Radius = 5 m x scale, never under the ring a click shows (5 m) nor under 7 m2 a man (`policy::ring_floor`: 5.2 m for twelve, 6 m for sixteen).
- Yaw = atan2(m[1], m[0]) of the 3x3 at `entity+0x50`; `Rotation -90` makes the marker's +X point
  along the drag. A click reads yaw -90 and scale 1.

### The squad plan (once per order, `detail::assign`, pure part `policy::plan`)
- One threat direction for everyone. Cover places inside the ring are surveyed once
  (`tactical_infantry::defend_places`); only places that shield from the threat are usable, a hiding
  place (kinds 6, 7) only indoors. Usable places are taken nearest the centre first, 2 m apart.
- Men left over lie prone in staggered rows 2.5 m behind the foremost taken cover, 3 m abreast, inside the ring; with no
  cover at all they fill the ring on a spiral. Nobody is planned on the enemy's side of the cover.
- Roles from weapon tags (`role_of` in `tu_infantry.cpp`): medic, sniper, machine gun, anti-tank,
  submachine gun, rifle. Specialists choose first (`policy::suits`): machine gun on the axis, anti-tank
  on a flank, submachine gun forward, sniper back, medic in the middle (not in front of it), so
  every man is near him. Cover outweighs all of that (`cover_worth`).
- For a click the search widens (1.5x, 2x, 3x, at most 30 m) while men are left without cover. A
  dragged ring is kept as drawn.

### Keeping the place: the squad's follow logic
The game walks a squad member back to his leader in three ways. All three are answered for a man who
holds a post (`defend_position::keeps_place`), through hooks in `tactical_infantry_module.hpp`:
- Idle regroup, `0x9B0B60`: a member (`0x91B310`: `brain+0x100` group has a leader at `group+0xA8` other
  than him) idle more than 15 m (20 x 15 world units) from the leader gets a move to him. Hook on
  `0x91B310`: "not a follower" for callers in `0x950000..0x9C0000` (the soldier's own states).
- Battle follow, `0x963C30`: answered 0.
- The follow flag, `brain+0x39C` bit 9. The squad sets it on its members (`0x94B300` after a leader
  change, `0x94B3E0` when the squad stops, more in `0x949450`), and sixteen functions read the bit
  directly. Hook on the setter `0x91B360`: not switched on for a posted man. On arrival the flag is
  cleared once through the same setter (it may have been set during the walk).
Without these, men posted in the open (and any man more than 15 m from the leader) walked off 3 to 20 s
after arriving, Hold Position or not. Men in cover were only spared because cover was near the leader.

### The player's orders come first
- `0x91B620(brain)` is called by the game for every member of a group when a command of the player's
  is delivered (one call site `0x8E7E4A`, a loop over `group+0x80..+0x88`, and a tail call for one man):
  it makes him ignore the enemies he is busy with (their `+0x6C` byte) and clears `brain+0x39C` bit 13.
  Hooked: `defend_position::on_command` marks the post, `keeps_place` is false from that instant (so
  the follow flag works again and followers of a group move go with their leader), and the post ends
  at his next tick. A man the defence had put prone is stood up (posture setter, 0), or he would crawl.
- Why a hook: a follower gets no order of his own for a group move, and bit 13 is no sign (the brain
  update `0x91C350` sets it again whenever he sees an enemy, and it is clear when he sees none).
- `brain+0x100` is not the object of `0x94B620` (its `+0x10` and `+0x190` did not behave as a "moving"
  bit and a destination).

### Checked in the sandbox (2026-12-07, automatic check `local-work/defend_accept.py` on the log)
- Open field, no cover, in contact: 9 of 9 and 12 of 12 men stayed within 0.4 m of their spot for 45 s.
- Sandbags, ring dragged to 8 m, 11 men: 3 behind the bags on the shielded side, 8 prone behind the
  cover line, nobody moved more than 2 m in 55 s.
- Sandbags, click, 10 men: all in cover on the shielded side (bags and fence).
- A normal move order to the posted men: all released at once, and they run (not crawl).
- Posture codes seen at chassis `+0x2C` / `+0x30`: 0 standing, 1 prone, 2 crouching.

### The soldier's decision (`policy::decide`, tested offline)
Every tick while he holds his place, from what he notices (`policy::Senses`); the first that applies:
shells within 45 m in the last 10 s: hit the deck (once), stay; shells over: up again (a man behind
cover to a crouch, posture 2; a man in the open stays prone); enemy armour within 60 m and no anti-tank
weapon: out of its sight; a man lost beside him: ask for a better place; else stay. Nobody runs while
shells fall.
- Shells and armour are ON by default (owner, 2026-12-07); `[testing] defend_react` in the INI chooses
  others for a test (bits: 1 shells, 2 armour, 4 losses, 8 foxholes, 16 medic tent; default 11 then, 15 since the loss reaction of the same evening: the
  tent is off by the owner's decision of 2026-12-07, it spends a kit on every Defend order, the mod
  chooses the spot, and its use as a supply point is unproven; read live). Losses is untested and off.
- Heavy impacts come from hit_the_dirt's queue (`next_shell`): signal type 5, radius 200 for a 105 mm
  round, published outside the serial section. The queue stamps each with the wall clock, drops its
  oldest when full, and hands out only impacts of the last second; the defence collects them twice a
  second for all the men (`detail::listen`).
- Artillery test 2026-12-07 (`local-work/dt.sh launch s2 sandbox shell bags 100`, `DT_REACT=1`; 18
  rounds of 105 mm walking in on the sandbags, 10 men): all 18 impacts heard, every holding man down
  in the tick of the first impact (30 to 40 m away), men behind the bags back to a crouch 10 s after the
  last one. 2 men lost (the same barrage without the reaction: 1 of 12 lost; one run each, so no
  verdict on casualties; two more runs with the reaction: 3 and 2 lost). In every run: the medics
  leave for the men knocked down (auto_medic doing its work) and their posts lapse; a man or two
  shifts a few metres along the bags during the barrage on his own. A man knocked down by a blast
  lies prone about half a metre from his place with `brain+0x39C` bit 0 set (often bits 17 to 19
  too), is not autonomous, and stays so for minutes: he is a casualty waiting for the medic, not a
  man who forgot to get up (letting the defence raise him regardless changed nothing). The scenario's
  last six rounds fall within 10 m of the bags, so the men at the bags are the ones knocked down.

- Armour (tank test 2026-12-07, `DT_REACT=2 launch t2 sandbox tank bags 90 imp`: a T-34 drives up to
  40 m, 10 m and through the sandbag position). First version (everyone without an anti-tank weapon in
  hand goes 30 m back): all 8 men, the anti-tank man included, ran into the open field as the tank
  came within 60 m, and again when it followed. Now: an anti-tank man (by role) stays; a man whose
  cover was chosen against the side the armour is on (within about 60 degrees, `policy::same_side`)
  stays; anyone else moves only to cover that shields from the armour within 15 m of where he is, and
  with none lies down where he is. In his refuge he moves on only when the armour has come round to
  another side. Test: the 6 men at the bags stayed, the medic in the open went to the bags, two men
  changed sides of their bags after the tank had driven through; 1 man lost. The original mod smokes
  the position against the tank, so screenshots show little: read the log.

### Reacting defence, 2026-12-07 late
- Losses are ON by default now (`defend_react` 15). Measured first: with the men 5 to 10 m apart the
  old reaction (a man within 4 m of a loss asks for a better place) never fires (two shelling runs,
  2 and 5 losses, no shift).
- New, `policy::may_refill`: cover a lost man held on the ground is taken over by the nearest man
  lying in the open (also one in a foxhole): a place lost 60 s to 10 min ago, nobody of the defence
  engaging an enemy, one man at a time, 30 s between looks. His spot becomes the lost place;
  `find_cover` within 1.5 m; Hold Position is lifted for the walk and set again on arrival. A place
  another member holds or walks to is no gap; an entry is dropped when the cover itself is gone.
- In game (`sandbox shell bags 70 noenemy`, 105 mm): one man lost at the sandbags, 71 s later a man
  from the rear "moving up to the cover a lost man held", in position 10 s after that, mode 1. With
  150 mm shells: four men lost at the bags, "no cover left where a man was lost" (the bags were hit
  too). With the three passive enemy riflemen of the scene in view nobody moves up: every man is
  engaging them all the time.
- Tank visit (`sandbox tankback bags 60 noenemy imp`): men without cover from it get out of its sight,
  shelter, and 60 s after it has gone "quiet again, returning to his place"; seen in two runs. In the
  first the anti-tank man was lost at the sandbags and a man from the rear took his cover over.
- After review: the take-over waits while any man of the defence is engaging an enemy (not only
  the man himself); a gap is not consumed when the man sets off (a place a member holds or walks to
  is skipped instead), so it is offered again if he does not get there; `shifting` is cleared when
  an errand takes a man mid-walk. The take-over was not seen again after these changes: the two
  later runs had no loss at a cover place.
- Men on their way no longer drop out: the game turns a man to face an enemy he sees, which ends
  the walk with a busy order slot; that released him (3 of 7 men in an assault run). He is sent
  again now (three times at most), and a busy man waits up to 15 s in `pending` whatever the count:
  the player's own orders end a post through `commanded`, so a busy slot is the game's doing.
- A man on one of the mod's errands at the press or on his way waits and is sent afterwards.
- Assault run after that (10 enemy infantry on the sandbags): the four men selected all held their
  places for four minutes; no man of ours was lost.

### A foxhole for every man in the open, 2026-12-08 (owner's play-test)
- Owner: "in an open field why doesn't everyone build a fox hole including the medic"; he counted
  three per squad. His log: of six men in the open the sniper, the medic and one submachine gunner
  (the leader) never dug: `build::may`/`has_tool` say no, silently.
- Now such a man is marked `undug` ("cannot dig in himself"), and a rifleman or submachine gunner of
  the same defence who has had his own try, can dig (same two checks) and is calm digs at that man's
  place ("digging in for a man who cannot"), then goes back; the man takes the hole
  (`hole_ready`, "taking the foxhole dug for him"). One try per man.
- In game (`sandbox none bags 900 noenemy`): medic cannot dig at +20 s; three men dig; 20 s after
  his own, a man digs at the medic's place (46 s), the medic takes it; four foxholes on the
  screenshot. First attempt failed: the leader (no shovel) offered first and used up the try.
- After review: a needy man keeps `undug` until he is in the hole (`dug_for` bars a second digger
  while one works, `helps` allows two tries); `hole_ready` is a time, asked for 10 s; the digger
  returns to the cover he had (`find_cover` round his spot also when `in_cover`); men aloft do not
  dig; a medic who puts up the tent is `undug` too.
- Second run, open ground, three needy men (medic, leader, sniper): three diggers at once 20 s
  after their own holes, all three needy men in their foxholes 105 s after the first spade; each
  digger back in his own ("work done, taking the cover at his place"). Owner's question
  answered: the digging is parallel, one digger per needy man.
- Not checked: the digger interrupted, a fight starting meanwhile, more needy men than diggers.

### Engineers, 2026-12-08 (owner: "have units place trenches small or big or even sandbags too if engineers are in play")
- Game data (`interface.pak` `action/fortify.set`): `foxhole` (30 s, cost 1), `foxhole_big`
  (`trench_engineer`, 90 s, cost 20, item trench), `barricade` / `barricade_sq` (sandbags, 10 s,
  cost 5), `hedgehog` (20 s, 5), `barbwire` (5 s, 2), `mortar_pit`, `tank_cover`. The perk
  `engineer` (`set/breed/presets/perks/skills.inc`) grants them; test breed `pioneer_builder`
  (`defend_threat.py` flag `engineer`: the second rifleman of each squad).
- Done: a man in the open who may build `foxhole_big` digs that instead of the foxhole
  (`engineer_works`, `defend_react` bit 32, on by default: default now 47). In game: "digging a
  trench", 108 s, then "work done, taking the cover at his place"; a revetted trench across the
  front on the screenshot. It costs the player 20 resources per engineer, unasked.
- Tried and taken out again: the engineer placing `barricade` 1.2 m in front of a man who cannot
  dig. First piece (8 m away) stood and the man took it; for men 14 m away the order ended after
  12 s with the engineer 7 m short of the ordered point (twice at the same place), and the man found
  no cover. Not understood: the `fortification_draggable` macro may read our second point (given
  for the yaw) as the end of a drag, or the order walks only so far. Open.
- Not checked: resources running out (cost is spent inside the game's sequence; the mod cannot
  read the balance), a trench on a slope, two engineers.

### Off and on again keeps every man's place, 2026-12-08
- Before: men in open spots (and men still digging) were planned afresh at the second press and
  walked to new spots, digging again there. Now `detail::left` remembers each man's place when a
  defence is switched off (10 min, he must still be within 3 m of it); `assign` keeps him there like
  a man in cover (`stays`, "stays at his place"), with `built`/`undug` carried over. Cover that
  `at_cover` finds again (a finished foxhole too) goes by that as before.
- In game, sandbags, no enemy: off/on after 150 s: `stayed=8`, all "stays in his cover" (four in
  foxholes); off/on after 40 s, mid-dig: `stayed=8`, three "stays at his place" while digging, the
  medic too. Before the fix the same run gave `stayed=5` and three men sent to new spots.

### Fortify pressed while the squad walks (owner's question, 2026-12-08)
- Measured: at the press every man's root order is already 0 (`brain+0xF0`), 2 s into a move
  order: the game ends the selection's orders when an action button is pressed. So the squad
  stops and fortifies where it stands; the destination is gone by the time the mod sees the
  press. A wait-for-arrival was written and removed again (it could never trigger).
  To fortify at the destination: press after they arrive, or read the move target in `pressed`
  before the game clears it (not looked into).

### Not done yet
- A re-plan of the whole squad after losses (only single gaps in the cover are filled).
- Return from a refuge when the armour has gone (60 s quiet) has not been seen in a test yet.
- A man in cover sometimes shifts a few metres on his own (seen: one anti-tank man, 3 m after 37 s).
- A medic or a man on a mod errand when the order is given is released and not posted again.
- "Good view point" in the choice of places; upstairs windows; cover type by weapon (window for the
  sniper, low wall for the machine gun): the kinds the game reports are not mapped yet.
- Markers stay on the ground; a quick click on a spot where a man lies did not place a marker in the
  test harness (a press-drag there did).
- The shell queue in hit_the_dirt (`next_shell`) is drained by the defence only while posts exist and
  `react_shells` is on; otherwise it fills and drops its oldest.
- The two generic hooks (`0x91B360`, `0x91B620`) sit in tactical_infantry's hook set. They do not
  depend on that module's toggle (its `accepting` flag is set whenever the hooks are installed), so
  moving them would only be tidiness; left where they are.
- Foxholes and the medic tent (owner: "go ahead with the recommendation", 2026-12-07; `namespace
  build`, state `building`): a man 20 s in position, idle, no shells or armour noted near, gets ONE
  try. A medic (first one of the defence) tries the stock `medic_rally` at the first of nine spots
  3 to 6 m behind the centre that is 3 m clear of the other men's places; a man in the open tries the
  stock `foxhole` at his place, turned to the threat. `build::start` makes the stock
  `Order::eFortifySequence` by hand for that one man (plan `0x8FEC20`, sequence `0x8FFF60`, given
  with `0x8047C0`, flags 5), so cost, tool and the breed's list are the game's (`build::may` =
  `0x1B6DC0`). No ghost outline is sent. While he works the game holds him: `s::autonomous` is false
  though `free_slot` reads true, so "busy" is either. Afterwards: cover within 2.5 m of his spot
  (the new foxhole) through the usual cover order, else back to his place.
  In game (sandbox, 8 men, no enemy): no crash in four runs; five dug in 30 s and took their
  foxholes, the medic's tent stood after 40 s; two men (sniper, one submachine gunner) gave up after
  8 to 12 s with no hole, in every run the same men: presumably no tool (`take_item`), not checked.
  Our order does not come through the player-command hook (no release).
  Not checked: under fire (the game's order just runs; our shell and armour reactions wait for its
  end); whether resupply or the medic module use the tent as a source; cost when resources are
  short; a save and load while a man builds.

### Changes of 2026-12-07 (second round, owner's review)
- Single-player only, enforced: `runtime::is_host_emit` (`0xC2B740`) is true only with the multiplayer
  core present in mode 2 (or 4) and the service's authority virtual true, so it is false in
  single-player; a marker seen while it is true is logged and ignored.
- The player's order: measured in game, placing the marker gives the men NO command through
  `0x91B620`. So every command ends the post at once (the old 0.3 s grace is gone). A command that
  reaches a man while a marker lies there that has no posts yet (`on_command` looks for one, once per
  command) is remembered (`detail::ordered_since`), and his post starts released; this also holds
  while the game is paused or slowed. Test: a right-click move 0.5 s after the placing click released
  12 of 12.
- Direct control (chassis `+0x18`) releases the man.
- Away from his place without an order of the player's: he keeps his post. While auto_medic has work
  for him (`auto_medic::occupied`, as medic or smoke donor) he is left alone entirely, and that
  module walks a Hold Position medic home itself (`return_home`); the same for resupply trips,
  squad logistics, scavenging and gun crews (`on_errand` in `tu_infantry.cpp`). Otherwise, away AND
  idle for 20 s: sent back (`again`), at most 3 times (`fetch_most`); busy elsewhere for 10 minutes:
  released (180 s was too short: two medics treating a string of wounded were dropped).
- The ring is the area: no spot is planned outside it. Open spots go in rows behind the FOREMOST cover
  in use, never in front of a man in cover within 2 m of his line of fire (`lane`); when the rows are
  full, the free spots of the even spread, then closer together.
- A click among the men (no further from their middle than they are spread, at least 3 m) with no
  enemy known is all-round: no facing, every cover place judged against an enemy straight out from
  the centre through it (`policy::outward`), each post's threat likewise.
- Cover by role: machine gun, anti-tank, sniper, medic, submachine gun claim in that order, and a
  cover place outweighs where a spot lies (`cover_worth`); riflemen take what is left. Test (12 men,
  6 cover places at the bags): mg, both at, sniper, medic and one smg in cover, rifles in the open.

- In-game checks of this round (2026-12-07, sandbox; `local-work/defend_accept.py` knows all-round
  orders and the line-of-fire rule now):
  - Sandbags, 12 men, 5.2 m ring: PASS, nobody moved more than 0.3 m in 40 s.
  - All-round (no enemy on the map, click between the men): 12 men, 9 in cover on the outward side,
    3 prone, PASS.
  - Artillery (18 x 105 mm, 16 men posted): all down at the first impact, no post dropped, nobody
    killed, 13 knocked down (the scenario's last six rounds land on the bags). A posted medic claimed
    a patient and threw smoke; he was knocked down 4 s later, so treatment and return were not seen.
  - Tank (comes to 10 m, then is taken off the map): six or seven men without shielding cover moved to
    the bags one by one and sheltered; after the quiet time they walked back and lay down at their
    own places. The first wait was 2 min 16 s: the "still dangerous" check looked back a whole quiet
    time and the quiet time was then counted again; it now looks back 3 s (`danger_fresh`).
    A tank driven "back" by the scenario parked 12 m away and the men rightly stayed sheltered.
- Test rig: the owner's second monitor is 2560x1440 (the first 5120x2160). The panel keeps its pixel
  size and its distance from the bottom-right corner (toggle 2474,1350; Defend 2474,1402); scene
  points scale by 2/3 about the screen centre. `local-work/NOGUARD` switches the PC-in-use guards off
  (owner, 2026-12-07). Wait 30 s after the mission's BEGIN mark before the first click.

### Foxholes and the medic zone: can the DLL start a stock fortify action? (static study, 2026-12-07)
Nothing below was run in game. Helper: `local-work/re/rt.py` (RTTI name to vtable, slots, xrefs).
- The game already has both: `foxhole` (macro "digging": 30 s, cost 1, item "foxhole", installs
  `soldier_foxhole`) and `auto_medic_place_flag` (installs `medic_zone`, the vanilla medic tent:
  `Entity::eMedicTentExtender`), in `interface/action/fortify.set`.
- Every `{Action}` of that file is an `Interface::Action::eFortify` (vtable `0x1143760`, base
  `eCustom` `0x1143650`). Registry: vector at `0x15CDEE0`/`0x15CDEE8`; lookup `0xB7B320(name*)`
  (name object at `action+0x400`).
- Stock path (what the panel does): eFortify slot 18 `0x1B7200(action, selection, params, flags)`
  picks the actors (`0xB90C40`), allocates a shared plan (0x390 bytes, ctor `0x8FEC20`, eight
  arguments not mapped), and gives each actor an `Order::eFortifySequence` (vtable `0x110BAD8`, ctor
  `0x8FFF60`) through `0x8047C0(actor, order, &flags)` (brain vt `+0x90`). The sequence's update
  (`0x900050`) checks and spends the cost (`Actor::eResourcesExtender`, float `+0x8C`), checks the
  soldier's `fortifications` list, and attaches the working order as its child.
- The working order: `Order::eCustomActionOrder` (vtable `0x1143C38`), plain factory
  `0xB7F4A0(action*, params*, flagbyte*)`. Params are 0xA8 bytes (ctor `0x7A7050`): `+0` type
  (0 point, 2 entity), `+4` and `+0x10` vec3 (install yaw = atan2 between them), `+0x20` entity ref,
  `+0x30` filename. Each instruction is a class (`install`: execute `0xB806A0`).
- Second pass (static, same day), the stock path for one actor:
  - Apply `0x1B7200(action, std::vector<actor*>* sel, params*, u8* flags)`. A one-actor vector whose
    brain passes `0x91B2E0` (squad leader test) is expanded to the whole group, and actors are sorted
    by fewest queued orders, so it may pick a squad mate. Flags: bit 0 keep the queue, bit 3 act
    without the host test and past the direct-control refusal, bit 5 one piece with rotation.
  - Who may: `0x1B6DC0(action, actor)` = action name in the soldier's `fortifications` list OR an
    item of the action's item list (`action+0x3E0`) carried. Count = floor(resources / cost
    `action+0x8C8`).
  - By hand: plan = `0x662D40(0x390)` then `0x8FEC20(plan, 0, params*, action+0x890, float
    action+0x8B8, bool bit5, int count, action+0x8D0)`; sequence = `0x8FFF60(xmm0 cost, rdx plan,
    r8 action, r9 flags*)` (0x3A8 bytes, takes a plan reference); give with `0x8047C0(actor, seq,
    &{u32 5, i32 [0x1584508]})`; drop our plan reference (`0x662AC0`). Params: `0x7A7200(params,
    vec3*)` makes a point target, `+0x10` = second point for the yaw; destroy with `0x565010` on
    `+0x30` and `0xB8EE0` on `+0x20`.
  - `0x8047C0` goes to human brain vt `+0x90` = `0x91DC20` -> `0x91E4C0` (bit 4 clears the queue,
    bit 1 inserts first, bit 2 appends, queue at `brain+0x40`). `s::attach` works on `brain+0xF0`
    instead, outside the queue the capacity count reads: prefer `0x8047C0`.
  - The ghost-outline command (id 0x55) is not read when the order is made; skipping it is guessed
    to lose only the outline.
  - Medic zone: same class and path, macro has only `install` (no cost, item, walk or animation).
    `eMedicTentExtender` has no per-tick update; its event handler `0x1C6770` binds the zone to its
    owner soldier and sets byte `brain+0x3D8`. "Medic only" looks like a panel condition.
    `eAutoMedicControl` is the toggle button, not the placement.
  - Cost is spent inside the sequence (`0x9003C7`), so both routes keep it. Not found: whether cost 0
    passes the "resources > queued pieces" test.
- Verdict: feasible with more work; untested in game. Guessed parts: yaw convention, flag 0x20 being
  enough, the skipped outline, who destroys the sequence's plan reference.

- The game already has the owner's tent (game files, 2026-12-07): action `medic_rally`
  (`building_expendable`: 30 s, cost 1, uses up one `tent_kit` item, panel `right_emplacement.set`)
  builds entity `medic_rally` (`construction/_military/medic_rally`), which includes
  `properties/resupply.inc` with `("supply_medic")` and an inventory box, so it is a medical supply
  point. Its props include `medic_tent`, the one our rules say not to reuse on entities of our own;
  building the stock entity through the stock action is a different thing, but check what the prop
  does there before relying on it. Separate from it: `auto_medic_place_flag` installs `medic_zone`
  (a 10 m zone marker, no cost, no item). Breeds list what a soldier may build
  (`fortifications "foxhole" "medic_rally" ...`); perks in `set/breed/presets/perks/skills.inc` add
  more. Not checked: which sandbox men carry `tent_kit` or `foxhole` items, and whether
  auto_resupply already treats a `medic_rally` as a source.

- Spacing (owner, 2026-12-07: the foxholes stood too close): men in the open are planned 5 m from one
  another (`open_gap`, the game's own foxhole spacing; rows 5 m abreast, 4.5 m deep, staggered) and
  2.5 m from a man in cover. One row spacing is chosen per plan: full, 80 % or 60 % (`close_rows`),
  the widest at which all the men fit behind the cover line. A click gives 28 m2 a man (`room`), a
  dragged ring is kept down to 11 m2 a man (`packed`). In game: 8 men on open ground at `room` 22 lay
  4.1 to 4.7 m apart (hence 28, not rerun), five dug in; sandbag ring 7 men PASS.

- The tool (2026-12-07): the men who gave up had no shovel (German breeds: riflemen, machine gunners
  and some others carry one; sniper, medic and most submachine gunners do not). `build::has_tool`
  asks the game the way the second half of `0x1B6DC0` does (inventory `0x7E0420`, iterator
  `0x7E1CE0`/`0x7E2220`/`0x7E2030`/`0x7E1EC0`, the action's item filter at `action+0xC8`), so a man
  without the tool is not told to build. In game at 28 m2 a man: seven men 4.6 to 5.3 m apart, the
  three with shovels dug in, nobody got up for nothing; sandbag ring PASS.

- Review round (2026-12-07, a Claude agent on the foxhole and spacing commits; engine calls checked
  against the disassembly, nothing serious). Fixed: a builder on one of the mod's errands, or busy
  past 120 s, goes back to the `holding` rules instead of being released; the tent flag is set only
  when a tent is started and belongs to that defence's centre (`tent_for`); the tent keeps clear of
  the builder's own place too; the log says "work done, taking the cover at his place" (it does not
  know a foxhole came of it).
- A click looks for cover beyond the ring (1.5 and 2 times, at most 20 m: `reach_most`, was 3 times
  and 30 m, too wide now that the ring itself is bigger). Men in the open stay inside the ring
  whatever cover is taken further out (`plan`'s `cover_within`); before, one far cover place spread
  everybody over the wider circle (seen in game: 8 men over 25 m).
- In game: shells starting while two men dug: they finished, took their cover and hit the deck, the
  others hit the deck at once, no crash. Tent (switched on for the test): up in 40 s, the medic back
  at his cover. Not rerun after the 20 m cap.

- Spacing again (owner, 2026-12-07: "a lot more spread out still"): `open_gap` 10 m (rows 10 m
  abreast, 9 m deep), `room` 118 m2 a man for a click (12 men: a 21 m ring), row passes at 100, 75,
  50 and 30 % (`close_rows`, 3 m). A dragged ring is still kept as drawn (`packed` 11 m2 a man). In
  game: five men on open ground 9.5 to 10.4 m apart, three with shovels dug in.

- Infantry assault (2026-12-07; `local-work/defend_threat.py` threat `assault`: ten Soviet infantry
  with a machine gun from 110 m, walking on to the middle of the position; Soviet `mid` breeds have
  no `sl`, a wrong breed name ends the game at mission load). Two runs, eight defenders each, one
  at the sandbags (two in cover, three dug in beside them), one on open ground (five dug in, 10 m
  apart, facing the wrong way because the click had no enemy to face): firing from about 55 m for
  two minutes, the enemy threw smoke, all eight defenders alive at the end in both, no post dropped
  or released, nobody left his place. Enemy losses not counted (off camera). No run without the
  defence to compare with, so no verdict on how much the defence itself is worth.
- A click with no enemy known faces away from where the men came from: in a test, move the men so
  that they arrive from the friendly side, or drag the order.

### Spacing around cover (2026-12-07, owner: "they should be spread more")

Before: a man in the open kept 10 m from other men in the open but only 2.5 m from a man in cover,
rows behind the cover line were squeezed to 3 m before the even spread was tried, and men in cover
stood 2 m apart. Seen in the sandbox: a click at the sandbags put seven men behind the walls 2.2 m
apart.

Now (`policy::plan`):
- Cover places are taken at least `cover_gap` (5 m) apart.
- A man in the open keeps the plan's spacing from every man, in cover or not.
- One spacing for the whole plan, the widest of 10, 7.5, 5 and 3 m at which all fit: rows behind the
  cover line (the first a full spacing behind it), then free spots of a fine even spread (six per
  man), those behind the line before those in front, none in a covered man's line of fire.

Sandbox, click at the sandbags, eight men, 17 m ring: four in cover 5.2 m apart, four in the open
10.2 to 11.1 m from their nearest man, three of them dug in. One of the four lies 10 m in front of
the wall: behind it the ring has room for three at 10 m.

A dragged ring was still kept as drawn then: 90 px gave a 5.3 m ring and the eight men 3 m apart in it.

Changed after that (owner asked whether the least ring should follow the squad's size): `packed`
11 -> 66 m2 a man, so the least dragged ring gives about 7.5 m between men (13 m for eight). The
ring the game draws during the drag does not follow this floor: it is the marker's own scale.

### What a spot can see (2026-12-07, owner asked for line of sight and vantage points)

The scene segment query (`0xA409C0` init, `0xA40A20` set, `0xA40AC0` run; `pr::segment`) takes two
free world points and needs no order or target, only an owner entity to leave out. `pr::visit_segment`
takes the owner from the thread-local `pr::scope.actor`; the view hook sets it to the scout for its
rays and puts it back.

`defend_position::view(w, actor, at, dir)` (set in tu_infantry.cpp): from 0.9 m above the ground at
the spot (a crouching man's eyes) to 1 m above the ground 40, 80 and 120 m out along `dir`; counts the
rays with no ground, building or vehicle in between (men and soft materials pass). A spot sees with
two of three clear. All-round, a man looks straight out from the centre.

`policy::plan` takes a `sees(at)` for spots in the open only. Order of tries: every man on a seeing
spot at 10 m, then at 7.5 m; then at 10, 7.5, 5, 3 m the seeing spots first and the rest of the men
wherever there is room. With no cover, the even spread is kept when every spot sees, and again when
none does. Cover places are not asked: a ray from the place itself
starts behind its own object.

Sandbox, click at the sandbags (eight men):
- No obstacle: 33 spots looked at, two foxhole spots moved, blind=0.
- A house (dutch_mod07) 20 m in front of the centre (`defend_threat.py ... block`): 14 spots looked
  at; the ten behind the house (x 498 to 774) scored 0, three 1, two off to the west 2; the one man
  in the open went to one of those two. Seven men took cover, three of them at the house.

Not known: what the query makes of bushes and tree crowns; the cost of a query (a plan asks for up
to a few dozen spots, three rays each, once per order); why no spot scored 3 in the house run. Not
done: height as such (a spot that sees further is not preferred over one that just sees), the view
from cover places, upper floors.

Ridge (`defend_threat.py ... hill`, centre (-100 3500) on the north edge of a flat-topped ridge of
the bootcamp map, enemy side south; the ground falls 3 to 4 m within 40 m south and 1.3 m within
14 m north). Twelve men, order dragged to face south, ring 15.9 m: 43 spots looked at. Every spot
7 m or more behind the centre scored 0 or 1, the spots forward of it 3, except a band of 0 behind
the stock sandbags and trench west of the centre. That is what the height grid predicts. First run:
six of the nine men in the open on blind spots, because once not every man could have a seeing spot
the plan ignored the view. After the change above: four blind, five seeing (the ring holds no more
seeing spots at this spacing). Six foxholes dug.

The test camera: the sandbox starts looking at about (0 0) and synthetic input does not scroll it
(minimap click, squad icon, arrow keys, screen edge all tried). `cam2` in defend_threat.py runs a
stock-style scenario cut 3 s in, after which HUD and control are back; a cut in the first frame
leaves the HUD hidden.

### Other stock maps (2026-12-07)
`defend_threat.py ... village` and `... wood` lay another stock map over the mission's own, the way
the E2E arena does (map files from multi.pak next to 0.mi; only maps with a 5-unit height grid pass
the stock check, several have a 10-unit one). Twelve men, order dragged to face north, ring 15.9 m.

- Village (1v1_fall_gelb_sum, centre (-950 1680), a yard between a house, a barn and row houses):
  68 cover places found, all twelve men in cover, nobody in the open, so no spot was asked for its
  view. Places lie along the walls and fences and inside the buildings (three men 7 to 8 units above
  the ground, the roofs hidden); the furthest is 15 m from the centre. All held their places for
  100 s. One foxhole was dug.
- Wood (2v2_marvie_ridge, centre (760 1000), about 28 pines within 16 m, ground rising to the east):
  32 cover places, five men in cover, seven in the open, six foxholes. 31 spots asked: 27 scored 1
  of 3, two scored 0, two scored 2. The two that see were both used; the other five men in the open
  count as blind and were spread by spacing alone. Whether trees or the ground further north block
  the 80 m and 120 m lines was not separated. One man in cover held 2.6 m from the place logged for
  him.
- No crash, no man left without a place on either map.

A box selection of the two 8-man test squads holds twelve men, not sixteen: a plain move order moves
twelve and leaves the same four (the second row of the second squad) standing, with no Defend order
involved. The marker's placers are then those twelve (`placer_men=12`); each squad selected alone
gives eight. Where the limit comes from was not looked for. `0x91B190(brain)` is: user-controlled
and bit 17 of `actor+0xDB4` set; `0x91B1C0` asks the same bit of the group's `+0xA8` actor.

On the multiplayer maps the minimap is larger: a selection box that starts at screen (100 150)
starts on it and selects nothing.

## History and findings (older sections, kept for the addresses and measurements)

## Input: the marker entity (as first built, two buttons)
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
- Fighters get spots spread (staggered, see below) along the line or around the ring (a clicked ring widens to keep 3 m
  of perimeter a man); medics stand 8 m behind the line's middle or at the ring's centre. The nearest
  free man takes each spot.
- Each man looks for cover within 15 m of his spot (the tactical-infantry cover search, `0x8B54A0` /
  `0x8B57F0`), accepting only cover that screens him (`0x8BB590`) from the enemy his group is engaging
  (`brain+0x3B8`, position `+0x28`), or, with none known, from a point 60 m out on the side away from
  where the men came from. Places within 1.2 m of another man's goal are skipped. Unscreened cover is never taken (owner,
  2026-12-06: men in front of the sandbags "defeats the purpose"); with no screened place free he lies
  down on his spot. He is sent with the
  game's own MoveToCover order (`0x8E2770`); with no cover, a plain move to the spot.
- In position (within 3 m of his goal when the walk ends) there is no lock on the man: the mod's
  tactical-infantry behaviour and the game take over (owner's decision, 2026-12-06). He stays a member
  of the standing defence (next section). A man who
  found no cover is put prone on arrival through the chassis posture setter (vtable slot `+0x170`, as
  hit-the-dirt does), so nobody is left standing.
- On arrival he is also put on the game's Hold Position mode through its own setter, `0x91B980(brain,
  mode)` (0 free, 1 hold, 2 zone; it rewrites `brain+0x398` bits 12..13 and deactivates the active
  child, as described for the old build under O-MOVE-MODE `0x903140`). Found in this build by its code
  shape: `mov r8d,[rcx+0x398]; shr 12; and 3; cmp edx; ...; and eax,0x3000; mov [rcx+0x398],eax`.
  Without it, men already engaging an enemy are walked out of cover by the squad's battle logic within
  seconds. The player's move orders still work, and the usual button switches the mode back.
- A walk that ends elsewhere with the man idle is tried again (three times); one that ends because he
  has another order (the player's) ends the post.
- Men under Direct Control, inhibited, downed or otherwise failing `ai_support::autonomous` are never
  ordered.

## Checked in the sandbox
- No enemy known: line beside sandbags and a fence, all 12 men sent to cover, still there after 50 s
  selected and a further 30 s deselected. Open field: men prone on the line.
- Men engaging an enemy, with Hold Position set on arrival: 12 sent to cover, at or beside the sandbags
  and fence after 55 s (a few kneeling or standing to fire next to their cover), then a far move order
  obeyed by all selected men. Without Hold Position the same run left about five men standing in the open.
- Barn (single storey, no roof), line drawn across it, before Hold Position was added: nobody went
  inside; the men lined up in front of its sandbag wall. Indoor positions and upper floors: not tested.

## Standing defence (owner's direction, 2026-12-06: "ai defends this position and moves and
repositions as it encounters things including artillery tanks, loosing guys in certain positions")
- A man in position stays a member: his place (`goal`) is remembered. He is never fetched back. A
  member more than 6 m from his place for 20 s (player order, medic or resupply errand, anything)
  leaves the defence. A new marker placed by him replaces his membership.
- Twice a second members are checked. A member who died or is gone while holding leaves a LOSS at his
  place: for 60 s nobody is sent within 4 m of it, and members holding within 4 m look once for cover
  that is free, screened from the enemy they are fighting and clear of the loss. Moving is when a man
  is most exposed (owner: be careful), so only one member moves at a time, a man looks again at the
  earliest after 30 s, and one who finds nothing better stays.
- The Hold Position call is made only for an idle man on free movement (it ends the active order, and
  Move in Zone set by the player is kept). The setter was not checked for a multiplayer wire command:
  treat the module as single-player only.
- Not built yet: reactions to shelling and to armour, re-spreading a thinned line, wounded (not dead)
  men as losses, returning after a threat has passed.

## Which places count, and staggered spots (2026-12-06)
- Cover kinds seen (`descriptor+0x00`): 1/2/3 corners, 4 window, 5 low cover (sandbags, fences), 6
  hide standing and 7 hide squatting behind something tall (no firing height), 8 lying behind a low
  obstacle, 9/10 bushes (names and firing heights from `decision-catalog-25492057.md`, cover kinds). Sandbags gave kind 5 only. At the 3-storey house: kind 6 both
  indoors behind the wall (man at z 20) and outside against it (z -3), kind 4 at a window, kind 2 at
  corners, kind 7 at a cart.
- A hiding place (kind 6 or 7) counts only indoors. There is no indoors flag: a place is taken as
  indoors when its owner-frame position (`+0x1C`) lies more than 1.2 m inside the outline of all places
  the same owner offered in that search (outlines are kept for up to 32 owners that offer a hiding
  place). Known slack: the inner corner of an L-shaped house counts as
  indoors; a search that covers only part of a house can reject real indoor places.
- Spots for three or more men are staggered: every second one 2.5 m behind the drawn line (or inside
  the ring), with small shifts along it. The drawn line is the front row; nobody is put on the enemy's
  side of it. Men who cannot be ordered at placement get spots shifted a quarter gap from the others'.
- Checked: sandbags, 7 men, all kind 5 behind the bags. House with enemy, 12 men: 6 kind 6 indoors, 1
  window, 3 corners, 2 in the inner corner of the L. Open field, 10 men in contact: two offset rows as
  intended, but 45 s later most were standing or kneeling to fire although each was set prone on
  arrival. OPEN: a lasting low posture for men in contact.

## Buildings (checked 2026-12-06, stock 2- and 3-storey houses placed in the sandbox, no enemy)
- The cover search offers places outside the walls and inside on the ground floor (kinds 1/2/3 corners,
  6/7 hide, 4 windows, 8). It offered no upper-floor place in about 8,000 dumped candidates.
- The cover descriptor carries no height or floor: `+0x00` kind, `+0x04` group, `+0x10` xy, `+0x18`
  owner entity id, `+0x1C` owner-local xy, `+0x38..+0x44` cover edge endpoints, `+0x80` score.
- Men sent upstairs by the player's own right-click stood at z 84.2 and 147.6 (ground floor 20). Their
  resident descriptors differ from search candidates (owner -1, `+0x30` = 0x00130001) and are identical
  across floors apart from the occupant: upper windows are probably reached by another order.
- Line 3 m south of the 3-storey house: 6 or 7 men inside on the ground floor behind the wall, one
  behind a cart. Line through the 2-storey house: all 7 inside on the ground floor, two at windows.
  Line beside the house with the front on its far side: 11 standing along the shielded walls, one inside.
- Men the mod may not order at placement (`s::autonomous` false: always so in an upstairs window,
  about 4 percent of samples on the ground) no longer leave gaps: the orderable fighters share the
  whole line, the others get spots spread along the same line and take them only if they become free
  within 15 s. Checked: 7 of 10 men upstairs, the 3 outside were spread over the full line
  (`ready=3`), the 7 lapsed and stayed in their windows.
- With a live enemy (south-east, 70 m), line 3 m south of the 3-storey house: 11 posts, all in
  position, nobody walked off in 90 s; four stood in the courtyard corner, the rest inside.
- Open: in one run 3 of 11 men left within 10 s of arriving (not
  reproduced, cause unknown); wall cover is standing cover; claims and arrival are 2D.

## Upstairs windows (researched 2026-12-06, not used by the module yet)
- A house is boarded like a vehicle. The player's right-click gives `eBoard` (vtable `0x110B590`), then
  `eBindForBoard` (`0x110AFD0`), `eMoveTask` (`0x1023970`) / `eMove` (`0x110C810`), `eRotate`
  (`0x110C760`); the man runs to the ground point under the window and is then placed at its height.
- Factory `0x8FADC0(target entity, const eName* place, byte option)`, already in the mod as
  `runtime::table().fn.board_order`. The game's own order had a wall piece as target
  (`dtch_md07_pc11`), place name "16", option 0. eName from a C string: `0x564E40(this, const char*)`,
  destructor `0x565010`; the seat pointer also works, since a seat starts with its name.
- Places: the house entity has wall-piece entities whose link node (`entity+0x560`, parent at
  `node+0x08`) points to the house. Each piece has a placer at `+0x568` (`placer+0x40` = piece) with
  seats at `placer+0x28`, stride `0x298`, the layout the tank modules use: name `+0x40`, bone name
  `+0x160` ("attachN"), resolved bone `+0x240` (world position at `bone+0xCC`; z 20.6, 84.2 or 147.6
  in `dutch_mod07`), flags `+0x248` (0x200 free, 0x20200 occupied), occupant `+0x280`, reservation
  `+0x290`. Seats without a resolved bone must be skipped.
- A man in a window (any floor) has `actor+0x1C0` bit 28 set: his link node has a parent (recomputed
  at `0x72E0F8`), link kind `node+0x7C` = 5. That is why `s::autonomous` is false there, so no module
  of the mod touches him. While he runs there under a player order, `brain+0x88` (item count of the
  embedded complex order at `brain+0x40`) is 1.
- Tried once with a temporary hook: `s::attach(man, Board(piece, seat, 0))` put two men at chosen
  windows on the first and second upper floor within about 4 s; a later player move order took them
  out normally. One house, no enemy. Unknown: how the game picks a seat per man, seat facing (bone
  matrix at `+0xA8`?), damaged pieces, behaviour under fire, option 1, multiplayer sync.

## Findings kept for later (not used by the code now)
- An earlier version held the men at their posts. In contact the game's squad battle logic re-orders
  men within seconds (MoveToCover `vt 0x1109C60`, move `vt 0x110C810`, or formation following with a
  free order slot); holding against it meant sending men back again and again.
- A move order the player gives a selection reaches the men through the squad: neither `brain+0x39C`
  bit 28 nor the squad waypoint (`group+0x1C8`) is set. Observed sign: `brain+0x39C` bit 13 clear while
  following such a move (6 of 8 samples), set otherwise (25 of 25). Meaning unknown.
- The squad follow flag is `brain+0x39C` bit 9, cleared by native `0x91B360(brain, 0)`.

## Not done yet
Roles other than the medic (machine gun, sniper, anti-tank), facing and stance in the open, removal of the
marker once the order is taken, a second rank when a line is too short for the men, true terrain defilade (reverse slopes, folds in the ground) for men with no cover object nearby,
sharing cover claims with tactical infantry, an offline fixture for
`placers`/`assign`, a live scenario with telemetry grading, the unload summary line.

### Wider fan-out in the open (owner, 2026-12-08)
- Owner: "fan out the positions even more if we do fox holes trenches and sandbags and make sure
  they're all facing the direction ... where the squad is facing". Men in the open are now 15 m apart
  (`open_gap`, `abreast`; rows 13 m; `room` 265 m2 a man), 3 m at the closest as before. Facing was
  already so: every work is begun towards the post's threat point, which with a front is one point
  60 m along the squad's facing.
- Seen in game (open ground, 8 men, `t58b.sh`): five men in the open about 17 to 25 m apart, five
  foxholes (two dug by neighbours), all rims towards the front.
- Owner's report "drag to cover silhouettes, then Fortify: nothing happens" did not reproduce
  (`t43b.sh`: 1 man kept his cover, 7 sent). When all men are already in cover they all keep their
  places by design, and only Hold Position and the lit button show it. A press while they still
  walk stops them where they are.
- Correction, same day (owner: "they don't all face the same direction"): facing was not so. One
  point 60 m ahead of the centre turns the works of men far out on a 15 m line inwards (a man 40 m
  to the side by about 34 degrees). `Post::front` now keeps the squad's facing at the press, and a
  fronted post begins every work towards `where + front`: parallel. All-round posts are unchanged
  (straight out from the centre). Seen in game (`t58b.sh`, facing west): four foxholes in view,
  every sandbag rim on the west side. Cover is still taken against the threat point.
- Later the same day, with 15 m spacing and parallel works (`f.sh`): hill 12 men (9 cover, 3 open,
  3 foxholes), village 12 of 12 in cover (4 at upstairs windows), winter wood 12 of 12 in cover; hill
  under 105 mm shelling: all 12 at their places afterwards (14 hit-the-deck, 13 up again); hill with a
  tank: 11 at their places, one rifleman walked 40 m towards the tank on an order that is not the
  defence's (left alone: no-conflict rule).
- Fixed on the way: a digger in three found no cover place in his own fresh foxhole at the moment the
  work ended and lay beside it; he now looks again from his place for some seconds (`hole_ready`)
  and gets in (seen on the hill). All-round, a foxhole dug for a neighbour faced the digger's threat
  point; it now faces straight out from the centre through the work.
- With an engineer in the squad (`f.sh fe1 none bags 900 240 noenemy engineer`, facing west): one trench,
  lying across the front (north-south), and five foxholes; 8 of 8 at their places.
- Two squads on one ground (owner: "do we also need to handle the same for overlapping fortify squads"):
  `policy::plan` takes `others`, the places of men of other defences; cover within `cover_gap` of one
  and open spots within the spacing of one are passed over. Unit test added. In game (`two.sh tf1
  fortify hill`): 14 posts, the closest pair of different presses 5.8 m, both in cover (the 5 m rule).
  Note for the test: the game merges a selection into one group, so the second press took 12 men,
  four of them from the first.
- Review of that: `others` now holds only men within the area plus 40 m, at their places (a man in a
  refuge counts at his place, a man upstairs not at all), so a defence elsewhere on the map no longer
  changes this squad's layout.
- Wood scene, one man in twelve "released" (runs wood and `wd2`): his cover place lay 3.5 m off and
  three walks ended without a step, so he dropped out of the defence. Now a man whose three walks ended
  within 15 m of his place takes the ground he stands on as an open place (prone, Hold, a foxhole
  later). Run `wd3`: nobody released, two men took that way, one of them dug in.

### Shape experiments (2026-12-08; owner: "keep staggered the default and run some experiments")
- Switch `policy::open_shape` (0 spread = default, 1 zigzag line, 2 straight line; `shape_gap` 8 m,
  `shape_zig` 4 m) and log line `DEFEND-TALLY men enemy_soldiers`. Script `local-work/scenarios/x.sh
  <run> <shape> <threat> <where> <start> <wait> [gap]` (rebuilds per shape), `DT_RAID=n` (n raider
  squads), `DT_SEED` (fall of shot).
- Infantry assault does not tell shapes apart: 12 men on the field beat 10 and 30 raiders with no loss,
  dug in (start 150) and not (start 45). The scripted raiders walk in.
- 150 mm shelling (18 rounds), field, 12 men (4 in cover, 8 open), dug in, men lost per fall of shot
  7 / 8 / 9: spread 3, 1, 4 (8 of 36); zigzag 5, 2, 2 (9); straight 4, 3, 4 (11). Three runs each: the
  order is as expected but the differences are within the scatter.
- Spacing under the same shelling (`room` 120 / 265 / 470, i.e. about 10 / 15 / 20 m): 7 / 8 / 7 men
  lost of 36. No gain from spreading wider.
- Owner: "there might be a trade off between spreading too much for artillery and fending off a wave of
  attackers", "since not all rifles will be in range". Weapon ranges (`set/stuff/*/.presets`,
  `*.pattern`): rifle 120 m, mgun 120, hmgun 140, pistol 70. Log line `DEFEND-RANGE nearest=<m>
  in_range=<n> of <men>` (men with an enemy soldier within 120 m; every 5 s while enemies live).
  Script `xd.sh <run> <depth_share> <room>` (raiders from 150 m: `DT_FROM=3000`; 4000 kills the game).
- Field, 12 men (4 on the cover line, 8 in rows behind): the position is about 70 m wide and 41 m deep.
  In range as the enemy closes: 3 at 119 m, 5 at 108, 8 at 97, 10 at 85, all 12 at 74 m.
- `policy::depth_share` (EXPERIMENT, default 1): the spread and the rows squashed front to back at the
  same ground a man. .4: 32 m deep, 10 in range at 92 m, 12 at 74 m. .4 with `room` 120: 12 at 82 m;
  shelling 1, 4, 4 lost (9 of 36). The gain is some 8 m of enemy approach, within the scatter of the
  shelling. The depth comes from the rows: men 15 m apart in staggered rows need 13 m a row.
- Not measured: a wave that can break the position (the scripted raiders cannot).
- Log line `FIGHT soldiers by owner: <owner>=<alive> ...` (every 5 s when it changes, with or without a
  defence; owner 0 the player, 2 the scripted enemy): the measure for the attack drills to come.

## Friendly men on the ground (2026-12-09)

- The plan's list of taken places (`others`) now also holds where every other living soldier of the
  player's side or an ally's (`auto_smoke::allies`) stands within the area plus `vantage_most`, fortified
  or not. Read once, at the press: a man who walks in later is not seen, and a man walking through at
  that moment blocks his spot.
- Log: `DEFEND-OTHERS posts=<n> friends=<n>` and one `DEFEND-FRIEND at=(x y)` a man.
- Seen in game (`local-work/scenarios/fa.sh`: both squads moved onto the hill, 7 fortified among 9
  others): the nearest planned place to a standing friend was 10.9 m away. One run, no enemy, no allied
  side in the scene (same code path as own men, but not seen).

## A fallen man's weapon (2026-12-09)

- Owner: when the machine gunner, the anti-tank man or the sniper falls, another man takes his weapon
  and ammunition, and the key place.
- The weapon itself is the original mod's job (`scavenge_module.hpp`: an idle regular rifleman takes a
  loaded machine gun, anti-tank rifle or launcher lying within 16 m, no enemy seen within 18 m, and on
  Hold Position goes back to where he stood). It never ran: `specialist()` asked whether the breed has
  the mechanic ability, and every soldier's breed has it (ordinary men repair at rate 0.5 at
  `info+0x1C`, a pioneer at 1.0). Now only a rate above 0.5 makes a mechanic. This changes the original
  mod for every soldier, the enemy's too: riflemen now do what its README says they do.
- The defence adds the place. `Post::role` (by weapon at the press; raised when a man is seen with a
  machine gun or anti-tank weapon, never lowered: a man who is hit drops his weapon before he counts as
  lost). `Loss::key` = the lost man's role was mg or at. After `loss_seconds`, with nobody fighting, one
  rifleman (`may_take_over`: one in the open before one in cover) gets the fallen man's place as his own
  (`took_over`: he moves up no more) and walks there by the ordinary `pending` path. One try a loss.
  A key place comes before a plain cover place. The medic takes no place at the front.
- Seen in game (`local-work/scenarios/fk.sh`, two scripted 150 mm shells on the gunner at the sandbags,
  no enemy; twice): gunner lost, 69 s later a rifleman from the open sets off, 14-15 s after that he
  carries the machine gun, and he holds the gunner's place to the end of the run.
- Owner, same day: do not send the man into harm's way (a place that is overrun), and leave the weapon
  of a man the medic can still revive. So: no man is sent to a lost man's place while an enemy is known
  within `gap_clear` (30 m) of it (`s::post_overrun`; the gap stays and is looked at again), and the
  scavenge module passes over a heavy weapon within 4 m of a downed, revivable ally (`patient_near`).
  Both pass the offline suites and one regression run; neither was seen to trigger in game.
- Not seen: the anti-tank weapon (same code path), the ammunition (the original takes loose rounds from
  a body only when the man is low), a take-over with an enemy in view, a gunner who falls in the open.
  Not built: the sniper's rifle (the original mod does not count it as a weapon to take up).
- Test rig: threat `kill` of `defend_threat.py` (`DT_AT="x,y[,150]"`, `DT_SHELLS=n`). The scripted
  `die` and `die_from_knife` effects and `{human {health 0}}` only knock a man down (the medic had him
  up again in 5 s); a real shell is what kills.

## The front at the press (2026-12-10)

Owner's play test: foxholes pointed wherever the men had last walked. The front is now chosen in this
order (`policy::front`): towards the enemy the side has seen within 30 s and 150 m of the centre (sum of
unit directions; enemies on every side give none); the squad leader's facing; the men's average facing;
all-round. Log `DEFEND-FRONT <which> (x y) sightings=n`. Seen in game: no enemy -> the leader's facing
(fe1); assault coming in behind a squad that had walked away -> towards the enemy (fe3, `scenarios/fe2.sh`).
Not seen: enemies on two sides.

## Squads side by side (2026-12-10)

A squad fortified within 40 m of the edge of its area of another standing defence (`policy::neighbour_metres`)
takes that defence's front, after the enemy rule and before the leader's facing, and its machine gunner
prefers the flank away from the neighbour (`suits(..., outer)`, `outer_worth` 2). Log: `DEFEND-FRONT the
neighbouring defence's ... neighbours=n outer=+-1`. Seen in game (fs7, hill, `scenarios/fs.sh`): second squad
took the first one's front, its machine gun 25 m out on the far side. Not built: splitting the frontage
(the second squad still centres on where it stands; its places only avoid the first squad's).
Test-driving: after a box selection the special panel is closed (toggle, then button); after a squad-icon
click it stays open.
