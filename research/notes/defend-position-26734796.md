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
- Each man looks for cover within 15 m of his spot (the tactical-infantry cover search, `0x8B54A0` /
  `0x8B57F0`), accepting only cover that screens him (`0x8BB590`) from the enemy his group is engaging
  (`brain+0x3B8`, position `+0x28`), or, with none known, from a point 60 m out on the side away from
  where the men came from. Places within 1.2 m of another man's goal are skipped. Unscreened cover is never taken (owner,
  2026-12-06: men in front of the sandbags "defeats the purpose"); with no screened place free he lies
  down on his spot. He is sent with the
  game's own MoveToCover order (`0x8E2770`); with no cover, a plain move to the spot.
- In position (within 3 m of his goal when the walk ends) the post ends: there is no lock on the man.
  The mod's tactical-infantry behaviour and the game take over (owner's decision, 2026-12-06). A man who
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

## Which places count, and staggered spots (2026-12-06)
- Cover kinds seen (`descriptor+0x00`): 1/2/3 corners, 4 window, 5 low cover (sandbags, fences), 6/7/8
  a place to hide behind something tall. Sandbags gave kind 5 only. At the 3-storey house: kind 6 both
  indoors behind the wall (man at z 20) and outside against it (z -3), kind 4 at a window, kind 2 at
  corners, kind 7 at a cart.
- A hiding place (kind 6 and up) counts only indoors. There is no indoors flag: a place is taken as
  indoors when its owner-frame position (`+0x1C`) lies more than 1.2 m inside the outline of all places
  the same owner offered in that search. Known slack: the inner corner of an L-shaped house counts as
  indoors; a search that covers only part of a house can reject real indoor places.
- Spots for three or more men are staggered: alternately 1.5 m forward and back of the drawn line (or
  ring), with small shifts along it.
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
  reproduced, cause unknown); wall cover is standing cover; claims and arrival are 2D; no run with a
  live enemy; no known way to order a man to an upper floor from the DLL.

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
