# Tactical advance — build 26734796

**Status: set aside on 2026-12-09, not in the mod** (see "Verdict" near the end). The files named below
exist only on the local branch `tactical-advance-experiment`. This note stays for its findings about the
game, which hold for any later feature.

Player feature, single-player only, infantry on foot. Module `mods/attack_move_module.hpp`, pure rules in
`mods/attack_move_policy.hpp`, tests in `research/tests/test_attack_move_26734796.cpp`, button in the
companion file mod (`filemod/src/attack_move.set`).

## What the owner asked for (2026-12-08)

- An attack move "similar to Defilade": a squad picks a drill by itself when it meets the enemy, and squads
  sent together work together.
- Drills to plan: cover to cover, fire and cover, smoke assault, flank, close assault, hold and suppress,
  break contact. The squad may fall back by itself when it goes badly.
- Each weapon has its own part: sniper, anti-tank, machine gun, rifle, SMG, flamethrower.
- Never duplicate or fight the original mod.
- Later: infantry behind a tank / a tank waiting for its infantry; own mortars and guns suppress the
  objective before the assault.

## How it is given

- The game has no attack-move input for the player. Checked: no such action in the player's `keys.set`, none
  in the orders panel; F5 (`actions/attack`) then a click is "attack this target".
- `Order::eAdvance` is not a player order either: the men get it by themselves in a fight (it was seen on
  single men with destinations a few metres away).
- A squad's destination (`group+0x144/+0x148`) changes by itself during a fight, so "the destination changed
  with no move command" is not a usable trigger (tried, false triggers every few seconds).
- So: a toggle button, like Recon area. **Tactical advance on, then an ordinary right-click** says where.
  The press arms the selected men; the move command is seen by the existing command hook; 0.3 s later the
  destination is read from the squad and the men are taken over. Any later command of the player's ends it.
- Panel slot: column 3, row 1 of the "special" panel (the supply state, empty for infantry). Column 1,
  row 0 is not free: a squad with a medic shows the medic's flag there.

## What it does

Owner, 2026-12-08, after watching the first build: "too upright when making contact", "spread out more",
"take up positions in cover", "go prone and move one guy at a time to take a cover / vantage position
until the whole squad is in range"; "a toggle that moves them into auto tactical mode and right clicking
follows the workflow".

1. The button is a mode. It stays on after an advance ends (arrival, falling back) and a new move order
   during an advance is a new advance. Only the button, direct control, Fortify or Recon end the mode.
2. Squads keep their own lanes in their left-to-right order, far enough apart for the widest squad
   (10 m a man, plus 10 m between squads).
3. Out of contact: legs of 20 m. Rifles and SMGs (lead element) go a leg first, to cover near their spot on
   the line; machine gun, anti-tank, sniper, medic, flamethrower (support element) follow.
4. Contact = an enemy the squad knows of within 150 m: in view now, or seen in the last 30 s. What is in view
   at one moment is far too few (1 of 27 behind sandbags), and the count jumps about, so the drill is chosen
   from the highest count of the last minute.
5. At contact every man lies down where he is, and the squad is split in two teams: riflemen and SMGs,
   and the heavy weapons (a squad of one kind, or with one gun for many rifles, is simply halved). Team 0
   goes to cover together while team 1 is the base of fire; then team 1 goes. Cover within 15 m, no two men
   within 5 m, crouched on the way, crawling with the enemy inside 40 m; a man who finds no cover lies
   where he stops. (Owner: "multiple men move at the same time ... but we still need a base of fire".)
6. Each man fights from three quarters of his own weapon's reach (`brain+0x14C`; seen: rifle 120 m, MG 130,
   SMG 70 to 80), between 40 and 100 m. (Owner: "certain weapons are effective at certain ranges so you
   don't need to close the distance and get killed".) Another round follows while any man is farther out
   than that. The drill, looked at again every 15 s:
   - **hold and suppress** (fewer than 1.5 men per known enemy): rifles and guns come to their distance;
     men with short weapons stay in cover where they are;
   - **fire and cover** (1.5 or more): the short weapons close to their distance too;
   - **break contact** (half the squad lost, or under 0.4 men per enemy with the enemy inside 60 m): 50 m
     back, to cover, and the advance ends there;
   - **handover** (test switch only): the original mod's own squad tactics run the fight.
   Shot at with fewer than two enemies known counts as contact with an enemy in strength at the objective.
7. No enemy known for 12 s: the walk goes on from the next leg ahead, on their feet. At the objective: to cover.

## Working with the original mod

- One gate in `tactical_infantry`: `detail::drill_allowed`, so its squad tactics may run a selected squad
  while this module hands a fight over. Nothing else in the original mod is changed.
- `keeps_place` is true while this module runs the squad, so the original squad tactics leave the men alone
  (the same hook Fortify and Recon use).
- Cover comes from `tactical_infantry::defend_cover_order`, roles from `refresh_carried_role`.
- No fire or movement mode is set, no lock: the player's next command ends the advance.
- Men in a Fortify position or in Recon are left alone; pressing the button ends those for the selection.

## Test rig

- `local-work/scenarios/gm.sh <run> <garrison squads> <wait_s> gbags` with `TAC=1` (button + right-click),
  `ATK=1` (F5 + click on the enemy) or nothing (plain move). 16 men against 3 squads of 9 on Hold behind
  sandbags, 100 m away.
- `gb.sh <tag> <runs> <wait_s>` repeats it; `GOH_ATTACK_DRILL=1..4` in the environment forces a drill.
- The select-all drag takes 12 of the 16 men at this camera; the other four go with a plain move.
- Log lines: `ATTACK-ASSIGN`, `ATTACK-SQUAD`, `ATTACK-DRILL`, `ATTACK-MAN`, `ATTACK-END`; `FIGHT soldiers
  by owner` is the score.

## Measurements (16 men v 27 on Hold behind sandbags, 100 m; ours v theirs alive after about 4 minutes)

Single runs differ a lot, so these are pointers, not results. Only 12 of the 16 were under the button.

| Way | Runs |
|---|---|
| plain move | 11 v 17, 14 v 19 |
| the game's attack order on an enemy (F5, click) | 15 v 7, 14 v 19 |
| first build: fight handed to the original squad tactics | 10 v 17 |
| drills by the leg walk, enemy counted as in view | 14 v 13 |
| the same, enemy counted as known | 8 v 16 |
| contact drill (down, one at a time), count jumping | 12 v 22 |
| contact drill, steady count: held and suppressed all the way | 11 v 17 |

## The owner's own way of playing, and the flank (2026-12-08)

"What I usually do when playing the game is attack prone, attack move so the soldier fires from their
current position or move to a cover space if it's nearby and if it offers better protection. I'll try to
split up my squad and go back and try to flank following the same rules of engagement of prone when contact.
My squad is usually spread."

- The first drill at contact is always hold and suppress: down, shoot from where you are. Cover only within
  8 m. Fire and cover can only come at the next look (15 s).
- After 20 s in contact, with the round over, team 0 flanks: 20 m back and 45 m out to the side it is
  already on, then in to a place 70 degrees round the enemy, 50 to 90 m from him; each man keeps his place
  in the team. Team 1 stays as the base of fire. The other side is taken when this one is off the map.
  On the flank the same rules: cover within 8 m, else prone.
- A man too busy shooting to take his turn within 12 s keeps shooting where he is (he used to block the
  whole squad's round).
- The fight is over 20 s after the last enemy stops being known (he is known for 30 s after he is seen).
- Run k2, 8 v 9: flank out at 27 s of contact, on the flank 2 minutes later, end 7 v 5 (plain move in the
  same rig not measured yet).

## One-squad rig (owner: "simplify the test so it's just one squad")

`TAC=1 bash local-work/scenarios/gm.sh <run> <garrison squads> 240 gbags one`: one squad of 8, started beside
the trees (from the centre the trees hide the enemy until 41 m). Seen: contact at 72 m, teams and reaches as
above. 8 v 9: 7 v 7 at the end; 8 v 18: 7 v 11, but that run was cut short by a command the test did not
give ("ended: player command", 27 s in) — not explained yet.

## Findings of 2026-12-09 (one squad of 8 against 18 dug in, lying behind sandbags)

What the game does, each seen in the log of a test fight:

- **The leader carries the player's move himself.** He has no order of his own and a path in his legs, so
  clearing the squad's walk does not stop him: he walked on alone to the objective. Half a second after the
  clearing, with his order slot free, the module's first order replaces his walk (`Man::force`).
- **An order to the leader echoes as a command to his squad.** The game's "commanded" call (0x91B620) then
  comes for every man, with nobody at the mouse, and ended the advance "by the player". Such calls within
  0.4 s of an order of the module's to a leader are ignored (`own_echo_until`), and so is any command with
  no input on the PC in the last second and a half (`player_input_recent`, `GetLastInputInfo`).
- **A command does not always reach every man.** Eight armed, the call came for the leader alone and he
  advanced by himself. A command to one armed man now counts for every armed man in his selection group
  (`told_group`, spread in the sweep before the batch is planned).
- **A shooting man takes no order.** He is not `free_slot`. In contact his turn waits three seconds, then
  what he does is broken off once (0x91DB30) so that turns and flanks happen.
- **"Not a follower" also means "not in the squad's battle".** `keeps_place` answers the game's follower
  question for a man the module runs. Given during a fight it took the men out of their squad's battle:
  they lay in reach and hardly fired. It is now given only outside a fight.
- **A man shoots at what he himself has in view.** What his side sees (game function 0x809b30, kept 30 s in
  `sightings`) tells the squad how many there are and where, but nobody fires at it. A lying man behind
  sandbags is in view only from close by: from 45 to 90 m men with a 120 m rifle had nothing in view.
  The game's rule is in `set/vision/spotting.inc` (a standing or kneeling man is seen from 100 m, a lying one
  from 50). So a place is chosen by what the man sees, not by his weapon's reach: with an enemy in view he
  stays; without, he comes up on a knee after 6 s, and still blind he goes a leg nearer on his team's turn,
  to 30 m at the nearest (`policy::contact_step`, `rise_after_seconds`, `blind_distance`).

Measuring tools added: the log line `FIGHT rounds fired by owner` every 15 s (each man's rounds for the
weapon in his hands going down; it does not count grenades and under-counts, so use it only to compare
runs), and three switches read from the game's environment: `GOH_ATTACK_FLANK=0` (no flank),
`GOH_ATTACK_STANCE=2` (kneel at contact), `GOH_ATTACK_TEST` (bits: 1 no `keeps_place` at all, 2 follow flag
left on at the takeover, 4 no stance orders).

Results, ours v theirs alive (8 v 18 at the start), about four and a half minutes unless noted:

| build | results |
|---|---|
| plain move | 8v15, 6v13, 6v14, 6v14 |
| drills before today (lying at 60 to 90 m, flank at 70 degrees) | 5v16, 8v17, 7v18, 8v18 |
| flank square on at 40 to 60 m, then close assault | 6v17, 7v15, 6v17, 5v17 |
| in the squad's battle again, place by sight | 7v16, 8v17, 7v14; 150 s runs: 7v12, 7v14, 6v14 |

Single runs differ by three or four men either way: fewer than five runs a side say nothing.

## Verdict of 2026-12-09: set aside

Owner, 2026-12-09: "if we feel the games own mod + original logic is better than what we have then no need
for this". Measured the same day, one squad of 8, men alive after about four and a half minutes (ours v
theirs), five fights a side where five are given:

| what ran the squad | against 9 dug in | against 18 dug in |
|---|---|---|
| plain move (the game and the original mod) | 8v2 8v3 8v4 7v4 8v0 8v2 | 8v6 7v16 8v11 8v12 6v6 |
| the module's own contact drill (down, turns, flank, close assault) | 8v1 8v0 7v7 | 5v10 5v18 6v18 |
| the fight left to the game where the enemy was met | | 8v16 8v18 8v15 |
| the same, pushing on a leg when at least 1.5 to 1 | 8v1 8v0 8v0 8v0 | 8v17 7v16 8v17 8v17 |
| the same, pushing on while nobody is lost | | 6v16 8v17 5v17 7v17 6v13 |

The module won only the easy fight, and there by little. Against the stronger enemy every version of it did
worse than a plain move: the game's own squad battle with the original mod's behaviours fights better than
anything that orders the men about or holds them back, and what kills is closing with the game's battle
running. So the feature is not in the mod. Its code is kept on the local branch
`tactical-advance-experiment` (button, module, policy, tests, the measuring switches), not pushed.

What would have to be different for a second try: a test enemy that punishes walking in (machine guns that
hit, mortars), since against these defenders boldness costs almost nothing; and a way to add to the game's
battle instead of replacing it (smoke before the last legs, a second squad as base of fire, own mortars on
the objective), each measured against the plain move with five fights a side from the first day.

## Open

- The enemy is known late and few at a time (one man at 72 m, the rest unseen), so the drill is chosen on
  thin knowledge; the "shot at" signal (`sensor+0x2F4`) never fired in these runs.

- Not yet built: smoke assault, flank, close assault; a part for each weapon in each drill (so far only
  lead and support elements); squads working together (base of fire).
- Two squads selected together came out as one squad of 12 in the test: the squad key (`brain+0x100`) was
  the same for all of them, also at the press. To look at.
- Holding at 60 to 85 m against a bigger enemy in sandbags is a stalemate that slowly costs men; breaking
  contact earlier, or smoke and a flank, is the answer to try.
- Men at sandbags stand or kneel as the game's cover places make them; some men still stood in the open in
  the last screenshot (not known whether they were under the button).
