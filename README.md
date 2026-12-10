# Gates of Hell: MP AI Overhaul

Host-only native AI overhaul for **Call to Arms: Gates of Hell - Ostfront** (Steam build `26734796`). Nothing in `resource/` or `.pak` files is touched, so vanilla multiplayer clients can join a modded host without installing the mod. Designed for multiplayer, singleplayer, skirmish, and Conquest; single-player host smoke testing is underway on build `26734796` ([live verification log](research/notes/level1-live-verification-26734796.md)), while multiplayer verification of the newer modules is still ongoing.

**Work in progress**: Still a lot of rough edges. Contributions welcome!

## Gameplay changes

Everything below works in both **Hold Position** (the GoH default) and **Move at Will**, except where noted.

### Combat & targeting

- **Attack Move** resumes sooner once infantry, vehicles or guns lose a viable target. A tank still halts for a visible enemy in range or a target it is actively engaging. [Build contract](research/notes/combat-hazards-26734796.md)
- **Explicit Attack** gives a living target up to 14 seconds to reappear in fog of war. At close range, infantry with a loaded firearm keep shooting a visible enemy when the game would otherwise switch them to a fistfight. [Build contract](research/notes/combat-hazards-26734796.md)
- **[Target prioritization & shell economy](research/notes/target-prioritization-26734796.md)**
  - Ranks visible enemies by weapon/ammo effectiveness, range, threat (including armor targeting nearby allies), penetrability, and clear line of fire, keeping live enemy armor above ordinary infantry behind light cover while demoting defanged or impenetrable vehicles.
  - Vehicles with a `>= 37 mm` cannon use an eligible mounted MG first against a lone soldier instead of wasting a shell, and keep an armor-piercing shell loaded or loading for visible enemy armor instead of cancelling an AP reload to fire HE at ordinary infantry (MGs, HE-loaded secondary turrets, close AT threats, and explicit player orders stay unaffected).
  - Multi-cannon tanks (`T-35`, `SMK`, `M3 Lee`/`Grant`, `Churchill Mk I`, `Panzer B2`) pick the highest-penetration gun against armor and the largest HE blast against infantry groups; secondary turrets keep engaging while an explicit `Attack` locks the main gun.
  - **Armor target memory & live allegiance checks** ([build contract](research/notes/tank-combat-improvements-26734796.md)): When an enemy tank slips into smoke or fog of war, tanks and turretless tank destroyers hold their main-gun and hull bearing for a few seconds instead of slewing away to shoot distant riflemen (while secondary guns, close AT threats, and newly spotted armor still engage immediately). Units also recheck live team ownership before autonomous fire so captured vehicles are not fired on by allies, and towed guns hold fire while hitched or being moved.
- **[Penetration-aware anti-tank AI](research/notes/penetration-at-26734796.md)**
  - Aims for lethal armor zones (hull, turret, engine, ammo) using the game's penetration profiles instead of minor components.
  - Keeps a viable chambered shell instead of needlessly reloading, checks all compatible ammo in inventory, and switches from large-blast HE to AP if friendlies are inside the HE blast radius of an open-top target.
  - Holds fire (aim-only tracking) when an unthreatened gun faces impenetrable armor beyond 35 m, when a towed/MG-less cannon only sees a lone rifleman beyond 40 m, or briefly while a slow-reloading cannon finishes settling after a wide traverse ([build contract](research/notes/tank-combat-improvements-26734796.md)).
- **[Soft-cover shoot-through](research/notes/lof-detour-soft-cover-26734796.md)**
  - Piercing rounds (AP, APHE, APCR, AT rifles, MGs, rifles) shoot through wooden walls, fences, trees, and thin masonry (`>= 75 mm`) when penetration clears every layer without detonating early.
  - Never fires through terrain, water, hard cover, other vehicles, or near friendlies; excludes HE, HEAT, AA, smoke, WP, and self-damaging HE blasts.
- **[Blocked explicit-Attack LOF detours](research/notes/lof-detour-soft-cover-26734796.md)** *(Move at Will only)*
  - Replaces blind random sidesteps for infantry and adds repositioning for blocked vehicles (which vanilla leaves idle), picking lateral or corner-clearing moves with clear LOF and low exposure while keeping the `Attack` target.
  - Stands crouched/prone infantry up in place when standing alone clears the shot; lets casemates and limited-traverse hulls rotate before moving.

### Infantry survival, tactics & grenades

- **Blast reactions.** A soldier trapped within a live grenade’s blast radius goes prone after escape fails. Idle soldiers on Hold Position also go prone under nearby heavy explosions when there is no enemy within 10 m. [Build contract](research/notes/combat-hazards-26734796.md)
- **Vehicle clearance.** Infantry can sidestep a moving vehicle, including a friendly tank reversing under Direct Control. A nearby live grenade takes priority over nearby fire for a soldier who is clear of the flames. A vehicle already on top of the soldier keeps priority over the grenade. [Build contract](research/notes/combat-hazards-26734796.md)
- **[Faster weapon changes](research/notes/combat-logistics-26734796.md)**
  - Soldiers who spot armor ready a carried anti-tank weapon sooner and keep it in hand while the vehicle is nearby; when infantry close in, a soldier carrying a launcher or an empty gun switches back to a firearm.
- **[Grenade friendly-fire clearance](research/notes/combat-logistics-26734796.md)**
  - Checks the landing point before an autonomous lethal grenade throw and holds the throw if it would endanger the thrower or nearby allies. Explicit Attack orders, Attack Ground orders, manual throws, and pure smoke grenades are unaffected.
- **[Early flying-grenade dodge](research/notes/grenade-escape-26734796.md)** *(overrides Hold Position)*
  - Tracks armed grenades in flight, predicts where they will land, and wakes nearby soldiers before impact while ignoring outbound throws landing safely away.
  - Soldiers leaving cover finish their escape sprint. Infantry dodging vehicles also keep running toward a safe destination as the vehicle passes. [Hazard response contract](research/notes/combat-hazards-26734796.md)
  - Sprints standing away from both the blast and known enemies instead of crouching into nearby cover, while preserving a player's own move order when it already runs safely clear of the blast ([build contract](research/notes/survival-logistics-improvements-26734796.md)).
- **[Close-range anti-vehicle grenades & AT rush](research/notes/close-grenade-26734796.md)** *(throws in any stance; rush on Move at Will only)*
  - Prioritizes nearby vehicles and crewed guns over rifle targets, pre-equips when a vehicle closes within throw range `+7 m`, and bypasses vanilla's 5–10 s weapon-switch delay without dropping held AT launchers, AT rifles, or flamethrowers.
  - Coordinates one thrower per target with failure backoff, leads moving vehicles, and checks friendly blast clearance (without blocking throws that can't harm closed friendly armor).
  - Molotovs aim for intact engines on all vehicles (including cars); frag grenades target exposed crew and open-top vehicles, never closed tanks. When soldiers have a loaded rifle, SMG, or MG with a clear direct shot at an unshielded MG gunner, they shoot the crew instead of grenade-rushing into the arc of fire ([build contract](research/notes/squad-tactics-improvements-26734796.md)). On `Move at Will`, up to two carriers sprint along multi-angle paths (`+15 m`) into throw range while auto-smoke yields to them.
  - **Cover-clearing frags:** Within close throw range (`7–22 m`), infantry also lob frag grenades over cover at stationary enemy infantry clusters, dug-in machine gunners/AT teams, or blocked defenders (always ranking anti-vehicle grenades higher, checking friendly blast clearance, and deconflicting one frag per target zone).
- **[Tactical infantry & squad movement](research/notes/tactical-infantry-26734796.md)** *(Move at Will only, except overflow cover)*
  - Exposed riflemen can fall back from nearby or attacking armor when they have no infantry target in range. Soldiers keep good firing cover during squad bounds. Medics, heavy weapons and their ammo carriers stay together on overwatch.
  - Ranks cover by threat screening, line of fire, and wider `5–8 m` anti-HE/MG dispersion (falling back gracefully when cover is scarce so soldiers still take cover rather than staying exposed), tries stance changes or sidesteps when blocked, holds screened cover through distant hits, and stops stale return walks. Selected squads keep priority.
  - **Overflow cover, open-ground anti-clump spreading & AI march cover** ([build contract](research/notes/squad-tactics-improvements-26734796.md)): After a squad finishes a move onto a trench or wall that runs out of slots, uncovered overflow soldiers take distinct nearby cover (including tightly bounded snaps on Hold Position when at least two squadmates are already in cover). Recently dismounted Move-at-Will squads fan out into nearby cover instead of bunching behind the rear door. When uncovered Move-at-Will infantry bunch within ~4 m under fire in open or sparse ground, excess soldiers fan laterally `5–8 m` apart toward nearby screened cover or low-exposure firing offsets without stepping toward enemies. AI-controlled squads marching across open fields break into spread-out nearby cover when they come under fire or suppression (never overriding player move orders or Hold Position).
  - **Burst-and-cover & cover ducking** ([build contract](research/notes/squad-tactics-improvements-26734796.md)): Instead of standing exposed staring down the sights during their mandatory between-burst pause or reload, uncovered Move-at-Will infantry immediately snap into nearby directional cover within 15 m (and retreating soldiers fall back right after firing their burst) without changing weapon fire rates. Soldiers already behind sandbags, walls, trenches, or corners duck down behind cover during reloads and longer rifle/SMG/sniper between-burst pauses, popping back up right as their weapon is ready to fire again (rapid-fire close MGs stay up to keep suppressing).
- **[Doorway & wall-edge stall recovery](research/notes/movement-convoy-improvements-26734796.md)**
  - Infantry and pushed guns that stall against a doorway or wall edge during a move try up to two short side or back-out nudges to clear the snag, then resume their original destination. Any new player order immediately cancels recovery.
- **[Recon area](research/notes/recon-area-26734796.md)** *(player command, single-player, needs the optional button file mod)*:
  - Select a squad and press **Recon area** (special orders panel, the eye). The men switch to **Return Fire** once and spread out wide, far from one another (30 m of radius per man, 60 to 160 m), each to a bush of his own where the ground has bushes, otherwise to a spot in the open where he lies down.
  - **Right-click** where you want them to look: the spots are chosen round that point at once and every man goes to his own, not in a bunch. The men you did not send keep their places.
  - With no enemy known within 150 m they walk straight there. Otherwise they go in bounds from bush to bush, sit a few seconds in each, and go on, crawling the bound when they know of an enemy within 120 m (a crawling man is spotted from half as far); a man caught walking by an enemy within 60 m stops, takes a bush within 15 m if there is one, and waits until it has been calm for 10 seconds.
  - At his place a scout lies in his bush on Hold Position: the game spots a man who lies from half as far as one who stands or crouches. Change his fire mode or movement mode yourself and your choice stands.
  - A scout that an enemy within 50 m sees, or that an enemy up to 150 m away is aiming at, breaks contact: he runs to a bush at least 10 m farther from that enemy (within 40 m) and returns to his spot when it has been calm for 45 seconds. Seen there a second time, he keeps the bush he fell back to as his place. Not on **Open Fire**: a man you let fight stays and fights.
  - Press the button again to end it: the men get the fire mode and movement mode they had. A man under direct control or put in a Fortify position leaves the recon. Pressed for fortified men, Recon area ends their Fortify position first: the newer of the two buttons wins. A save made during a recon loads with the men where they were, still on Return Fire and Hold Position, but with Recon off: press it again, or set their modes by hand.
  - Limits: hiding places are bushes only for now; the area size is the mod's choice; a game loaded from a save made during recon keeps Return Fire and Hold Position on the men but no longer tracks them.
- **[Fortify position](research/notes/defend-position-26734796.md)** *(player command, single-player, needs the optional button file mod built by `filemod/build_filemod.ps1`)*
  - Select one or more squads and press **Fortify position** (special orders panel): they fortify the ground they stand on. Cover with a view to the front is taken first. Cover that sees nothing is taken only when the open ground sees nothing either. The machine gunner, the anti-tank man and the sniper leave cover they see little from for a spot with a clearly better view, a crest for instance, also when they were in that cover already. A medic in cover at the front moves back to the middle. In a town the squad garrisons the houses: with a house close by (within 20 m), the machine gunner, the sniper, the anti-tank man and the riflemen go to free upstairs windows that look towards the enemy, and the submachine gunners and the medic take cover on the ground floor and around it. A move order brings the men down again. Men who find no cover lie where they see furthest to the front, on a crest or forward slope up to 40 m from the squad's middle if their own ground sees nothing. The button shows pressed in while the selected men are fortified. There is nothing to place or aim: the middle of the men is the centre, the area is sized from their number (about 17 m out from the centre for eight men), and the front is the way the men are facing when you press; with an enemy in sight within about 150 m the squad fronts towards him; otherwise it takes its squad leader's facing, so the foxholes and trenches of one squad always lie the same way and do not follow the last walk. A squad fortified beside one that already holds takes that squad's front (unless an enemy is in sight) and puts its machine gun on its own outer flank, so the two guns stand at the ends of the shared line. The men take the cover in the area that shields them from the front, machine gunners, anti-tank men, snipers and medics first, and at least 5 m from one another, so a sandbag wall holds a man every few metres and not the whole squad; those without cover lie down about 15 m from every other man (closer if the area is crowded), behind the cover if there is room there, never in a comrade's line of fire, and where possible on a spot with a clear view to the front: a spot behind a house or a rise is passed over for one that sees. They stay there instead of drifting back to their squad leader. Press the button again with the same men selected and the defence ends: they get up and are their squad's again. Any order you give a man, or taking him under direct control, also ends it for him at once. A man who is already in cover that shields him to the front keeps his place (put men where you want them with the game's right-click drag first, then fortify); the others are arranged around him. Squads fortified on the same ground keep clear of one another's places. So do the men around them: where any other soldier of yours or of an ally is standing when you press the button counts as taken, fortified or not, so nobody is sent on top of him or into his cover. As with any order in the game, at most 12 men of one selection take it; fortify larger groups a squad at a time.
  - Near a building, men use windows, corners and places inside; a bare outside wall where a man could neither see nor fire is not used.
  - Each man is switched to **Hold Position** as he arrives. Ending the defence with the button switches it off again; after a move order of yours it stays as the game leaves it.
  - Under heavy shelling every man goes flat where he is and comes back up when it stops. When an enemy tank comes close, anti-tank men and men whose cover shields them stay; the others move only to nearby cover that shields them, or lie down.
  - After about 20 quiet seconds in position, men left in the open dig the game's own foxhole at their place and get into it. It goes through the game's own build order, so its rules hold: the price, the tool, and what a soldier is able to build (a man who cannot simply lies down again). Switching Fortify off and on again leaves every man at the place he had. An engineer digs the game's bigger trench instead (90 seconds, 20 resources). A man the game does not let dig (no shovel: the sniper, the medic, the squad leader) gets his foxhole from a rifleman or submachine gunner of the squad who has finished his own. One try per man. Optional and off by default: a medic carrying a tent kit puts up the game's own medic tent just behind the middle (it uses up a kit on every Defend order). Both are chosen with `defend_react` under `[testing]` in the INI: add 1 shells, 2 armour, 4 losses, 8 foxholes, 16 tent, 32 engineer works (default 47). Losses: when a man who held cover is lost and it has been quiet for a minute, one man lying in the open (never the medic) moves up and takes that cover, so the position keeps its front. When the machine gunner or the anti-tank man falls, a rifleman goes to his place first, a rifleman in the open before one in cover; there the mod's battlefield-weapons behaviour has him take up the fallen man's loaded weapon, and that place is his from then on. One man at a time, only in a lull, and never to a place with an enemy known within 30 m of it: that place is looked at again later. A place nobody can take stays unmanned.
  - In position, the usual infantry behaviours above (cover ducking, grenade dodge, medic, resupply) apply as normal: a medic still goes to the wounded with smoke first, and returns to his place afterwards. The enemy AI never uses this, and it is ignored in multiplayer.
- **[Local pursuit & flag-capture finish](research/notes/tactical-objectives-26734796.md)** *(Move at Will only)*
  - Idle squads follow recent enemy sightings within 28 m by default, up to 33 m from their anchor. Soldiers in cover hold their position while the group is threatened.
  - Once local threats clear, up to four squadmates finish an uncontested capture point within 35 m. Combat, grenades, and support jobs always take priority.

### Support & defensive reactions

- **[Auto-Smoke](research/notes/auto-smoke-26734796.md)** *(any stance; soldiers stay on Hold Position)*
  - **Vehicles:** Pop smoke dischargers when tracks, engine, or any cannon are damaged or after a heavy/penetrating hit under AT threat (25 s cooldown).
  - **Pinned squads:** One squadmate throws smoke 6–12 m toward the threat when suppressed, losing morale, or taking heavy fire (25 s squad / 20 m group cooldown).
  - **Offensive forward smoke** *(Move at Will only)*: Healthy, non-medic riflemen with squad smoke in reserve (`>= 2` pure smoke grenades so emergency defensive smoke is preserved) pitch smoke forward (`10–20 m` toward the enemy) to blind actively firing enemy machine guns, field guns, or covered infantry clusters beyond 35 m—keeping close-assault and frag sightlines clear without blocking emergency defensive or medical smoke.
  - **Medics:** Screen downed allies toward the threat before reviving.
  - Never triggers White Phosphorus (WP) grenades or WP vehicle launchers.
- **[Auto-Medic](research/notes/auto-medic-26734796.md)** *(any stance; Hold Position returns to post)*
  - Idle medics claim the nearest reachable downed ally within 36 m (one medic per patient), backing off temporarily from unreachable or failed revives so they can move on to other casualties ([build contract](research/notes/survival-logistics-improvements-26734796.md)).
  - If out of smoke, fetches one smoke grenade from an idle ally within 24 m (preferring spare stacks; never taking another medic's last smoke), throws a screen, waits for the plume, and revives — or revives unscreened if no donor is nearby and no enemy is within 25 m.
  - On `Hold Position`, walks back to post afterward unless interrupted or enemies close within 10 m.
- **Battlefield weapons and first aid.** Disarmed soldiers and soldiers who have exhausted their firearms can pick up a usable dropped gun. Regular riflemen can stow their rifle to pick up a loaded machine gun or anti-tank weapon (medics and pioneers do not; nobody takes the weapon of a man who is down and can still be revived). Infantry can also collect compatible ammunition or bandages from fallen troops. They wait until both the soldier and the supplies are clear of nearby enemies, then return to their post on Hold Position. [Build contract](research/notes/repair-recrew-scavenge-26734796.md)
- **[Squad ammo, bandages & battlefield scavenging](research/notes/combat-logistics-26734796.md)** *(any stance; Hold Position returns to post)*
  - Idle soldiers bring compatible ammunition to a nearby gunner running low or a bandage to a wounded ally who has run out, giving squadmates first choice.
  - When no living ally has spare rounds — including for picked-up weapons — soldiers running low scavenge compatible loose ammo from a safe nearby fallen soldier, ground box, or idle friendly vehicle within 20 m and return to post on Hold Position ([scavenging contract](research/notes/survival-logistics-improvements-26734796.md)).
- **[Auto-Resupply](research/notes/auto-resupply-26734796.md)** *(any stance; Hold Position returns to post)*
  - Dry infantry, crewed guns, and vehicles (including any empty turret on multi-cannon tanks) move up to 60 m to the nearest safe friendly flag, ammo truck, or crate (25 m enemy buffer; up to four units spaced around the point) and wait until topped off.
  - On `Hold Position`, walks back to post afterward unless interrupted or enemies close within 10 m.

### Armored vehicles & crews

- **[Safer dismounts & emergency transport unload](research/notes/combat-logistics-26734796.md)**
  - When the crew or a nearby ally has spotted enemies, dismounting passengers favor an open exit on the far side of the vehicle.
  - Damaged or burning transports — as well as stopped or immobilized transports under a close anti-tank threat — unload their passengers automatically.
- **[Stationary tank facing](research/notes/tank-facing-26734796.md)**
  - A stationary tracked tank can turn its hull in place toward a threat spotted by its crew or a nearby ally. It turns only when the change would substantially reduce its estimated exposure. The turret keeps its own aim. Against threats on opposite flanks, the hull favors the main gun’s target and pauses after an interrupted turn.
  - Works on Hold Position and Move at Will. Your move, attack, and face orders take priority. On Hold Fire, the tank stays quiet unless it has recently taken a hit or the contact is already attacking or threatening it.
- **[Tank obstacle crushing & front-armor reversing](research/notes/tank-crusher-26734796.md)**
  - Tracked tanks push through fences and crushable cover in combat instead of detouring around them.
  - Short pullbacks (`<= 45 m`, up to `135°` turns) reverse with frontal armor facing known enemies within 180 m instead of turning around.
- **[Vehicle convoy spacing & passing](research/notes/movement-convoy-improvements-26734796.md)**
  - Following vehicles pause briefly instead of ramming into a moving friendly leader, and pass cleanly around a stopped friendly vehicle when open ground permits before resuming their destination. On narrow roads or bridges they hold behind the leader instead of swerving into obstacles.
- **Field repairs for trucks, halftracks, armored cars and crewed guns.** Crews can repair a broken engine, wheel, track, gun or shield. An enemy visible within 25 m keeps the crew aboard for minor repairs. A working two-man gun keeps its gunner while the other crewman repairs. [Build contract](research/notes/repair-recrew-scavenge-26734796.md)
- **[Field mechanic](research/notes/field-mechanic-26734796.md)** *(the player's soldiers, single-player)*: an idle mechanic on foot (a pioneer; not an ordinary soldier) who carries a repair kit goes to a damaged vehicle of yours within 40 m and repairs it with the game's own repair order. Only out of combat: no enemy in his view within 25 m, the vehicle not under fire and with no enemy that has a line to it, and standing with no order of its own. Crews are not taken from their vehicles for it. There is no button: any order of yours takes him off the work, and `field_mechanic=false` under `[modules]` in the INI switches it off.
- **Recrewing heavy weapons.** Idle infantry can man an intact, supplied gun belonging to the same player. Hold Position limits volunteers to 8 m. A surviving crewman who deliberately dismounts gives the gun a 30-second pause before volunteers can board. [Build contract](research/notes/repair-recrew-scavenge-26734796.md)
- **[Tank Auto-Repair](research/notes/tank-auto-repair-26734796.md)** *(any stance; crew re-board automatically)*
  - **Broken hull:** Tracks the crew across delayed ejections, sends crew out in parallel (up to available kits and damaged parts) starting with the hull, and re-boards them once seats unlock.
  - **Turret/cannon/mantlet + broken track:** Sends up to two crew (preferring kit carriers, mechanics, and non-gunners while keeping working cannon gunners seated) to repair guns -> turrets -> mantlet -> remaining parts past vanilla's two-attempt cap before re-boarding.
  - Holds seated tank crew inside armor while the hull is actively taking fire, while any enemy is spotted within 45 m, or while an enemy vehicle/gun or active attacker has line of sight within 140 m (waiting for smoke or a lull before dismounting). Also backs off briefly after manual crew disembarks (25 s) or repairer casualties (8 s).
- **[Automatic crew seat swaps & passenger refill](research/notes/tank-crew-fill-26734796.md)**
  - Surviving crew move from the least critical occupied seat to keep essential main-fighting seats manned (main gunner, driver, and main loader, without pulling secondary cannon gunners into loader or shuffling interior crew between secondary turrets). External hull riders and passengers still refill all crew positions in priority order (main gunner, driver, loader, commander, and secondary gun crews).
  - Tank hull riders, halftrack and APC passengers, and soldiers seated in armored cars or trucks can fill vacancies. Crewed guns can redistribute their crew while deployed. Waits for in-flight internal seat moves to finish, backs off when a seat change stalls or stock turret allocation reclaims a crewman, and keeps roof gunners and towed/pushed gun crews at their posts.
  - A driver with no movement order can take the gun when immobilized or facing a visible enemy. A lone gunner can return to the wheel for a move order if the vehicle is mobile. Both swaps give an available passenger first choice and have a three-second cooldown.
  - Passenger fills favor crewmen and mechanics first, ordinary infantry next, and medics or soldiers carrying live AT gear last. They leave room for returning repairers, respect allied ownership, and pause for 10 seconds after a manual crew disembark.

### Engine fixes & lull reloading

- **[Engine fixes & lull reloading](research/notes/engine-fixes-26734796.md)**
  - After self-healing, a soldier with an empty hand draws the weapon they put away. Infantry caught in a fire move to reachable ground outside the flames.
  - Defenders can break a line of windowpanes when every obstruction is breakable glass. Soldiers on Hold Position can rise in place for a clear shot or to defend themselves at close range.
  - Infantry top up magazines at or below 35% during a lull while a visible enemy within 35 m takes precedence; player-owned units keep their firing order through a reload.
  - Repairers keep their kit after an interrupted, unfinished repair and pick separate damaged components. Followers and boarding troops tolerate small destination changes before replanning.
  - Player-owned units remember a target for up to 20 seconds. A burning vehicle that can still fight remains a candidate, and a nearby contact no longer hides a more useful target from the target-prioritization module.

## Loading the mod

1. **Build the DLLs** (requires MinGW-w64 and MinHook; see [DEVELOPMENT.md](DEVELOPMENT.md)):
   ```sh
   ./scripts/build_ai_dll.sh
   ```
   This outputs `version.dll` and `goh_ai_mod.dll` under `local-work/build-ai/`.
2. **Copy both files** (`version.dll` and `goh_ai_mod.dll`) into `Call to Arms - Gates of Hell/binaries/x64/`.
3. **Launch normally through Steam.** `version.dll` loads `goh_ai_mod.dll` into `call_to_arms.exe` (skipping the editor `call_to_arms_ed.exe`), verifies the exact Steam build `26734796` binary before hooking, and writes `version_proxy.log` and `goh_ai.log` beside the DLLs.
   - **Linux / macOS (Proton / Wine):** Set Steam launch options to `WINEDLLOVERRIDES="version=n,b" %command%`.
   - **Multiplayer:** Only the **host** installs the mod; vanilla clients need no files.
   - **Uninstall:** Remove `version.dll` and `goh_ai_mod.dll` from `binaries/x64/`.
   - *Note:* Drop-in `version.dll` auto-loading has been verified live on build `26734796` (single-player host; see [live verification log](research/notes/level1-live-verification-26734796.md)). `goh_ai_mod.dll` can also be injected directly into a running `call_to_arms.exe` with any x64 DLL injector.

### Optional configuration (`goh_ai.ini`)

No config file is required — everything runs with balanced defaults out of the box. To customize behavior, place a `goh_ai.ini` file beside the DLL. Changes under `[modules]`, `[tuning]`, `[testing]`, and `[logging]` (`level`, `flush_ms`) hot-reload once per second while the game is running; `filename` and `[smoke]` are read at startup.

- **Benchmarks & replay speed.** Under `[testing]`, set `ai_player_mask=0x1` for player 0 or `0x2` for player 1 (combine bits for multiple players; default `0xFFFFFFFF` enables all players, `0` runs stock AI on every side while telemetry keeps recording all players). Set `sim_speed` (`0` / `off` for stock speed, or `0.25–20`) to override the host simulation speed multiplier for accelerated AI-vs-AI benchmark runs.
- **`[modules]`** *(all default `true`; set any key to `false` to disable)*:
  - **Combat & targeting:** `advance_responsive`, `attack_order_polish`, `target_prioritization`, `penetration_at`, `soft_cover_lof`, `attack_detour`, `tank_target_memory`, `cannon_aim_settle`, `allegiance_guard`
  - **Infantry & tactics:** `hit_the_dirt`, `crush_avoidance`, `grenade_dodge`, `close_grenade`, `cover_frag`, `tactical_infantry`, `burst_cover_evade`, `tactical_objectives`, `defend_position`, `fast_weapon_swap`, `grenade_ff_guard`, `overflow_cover`, `weapon_team_cohesion`, `mg_crew_small_arms`, `field_mechanic`, `movement_recovery`
  - **Support & logistics:** `battlefield_scavenge`, `recrew_weapons`, `auto_smoke`, `offensive_smoke`, `auto_medic`, `auto_resupply`, `squad_logistics`, `ammo_scavenge`
  - **Vehicles & crews:** `nontank_auto_repair`, `tank_facing`, `tank_crusher`, `convoy_spacing`, `tank_auto_repair`, `safe_disembark`, `transport_unload`, `tank_crew_fill` *(master switch for `internal_crew_swap` and `nontank_crew_fill`)*
  - **Engine fixes & reloading:** `engine_fixes`, `lull_reload`
- **`[tuning]`:** Adjust search radii, cooldowns, and thresholds (invalid or extreme values are safely clamped).
  <details>
  <summary>All tuning keys, defaults, and valid ranges</summary>

  | Key | Default | Range |
  |---|---:|---:|
  | `grenade_detect_radius_m` | `22` | `6–60` m |
  | `grenade_danger_radius_m` | `4` | `2–20` m |
  | `smoke_vehicle_cooldown_s` | `25` | `5–120` s |
  | `smoke_infantry_cooldown_s` | `25` | `5–120` s |
  | `medic_search_radius_m` | `36` | `10–100` m |
  | `squad_share_radius_m` | `18` | `6–40` m |
  | `recrew_search_radius_m` | `28` | `8–50` m |
  | `scavenge_search_radius_m` | `16` | `6–35` m |
  | `scavenge_radius_m` | `20` | `6–40` m |
  | `resupply_search_radius_m` | `60` | `15–150` m |
  | `objectives_pursue_radius_m` | `28` | `15–120` m |
  | `objectives_cap_radius_m` | `35` | `10–80` m |
  | `lull_reload_ratio` | `0.35` | `0.10–0.75` |
  | `tank_facing_min_angle_deg` | `24` | `15–60°` |
  | `tank_memory_hold_s` | `5` | `1–15` s |
  | `cannon_settle_max_s` | `1.8` | `0.3–5` s |
  | `overflow_cover_radius_m` | `8` | `3–20` m |
  | `movement_stall_s` | `2.5` | `1–8` s |
  | `convoy_gap_m` | `8` | `4–20` m |
  | `crew_fill_emit_backoff_s` | `10` | `1–60` s |
  | `soft_cover_log_interval_ms` | `1000` | `100–60000` ms |

  </details>
- **`[logging]`:** `level` (`off`, `error`, `summary`, or `verbose`; defaults to `summary`), `filename` (log filename beside the DLL; defaults to `goh_ai.log`), and `flush_ms` (`0–10000` ms; defaults to `500`).
- **`[smoke]`:** Optionally list extra non-WP smoke grenade or launcher names from third-party mods (`extra_grenades`, `extra_programs`, comma-separated); White Phosphorus and explosive items remain strictly blocked.

## Acknowledgments

All AI modules are implemented from scratch as native engine hooks without borrowing scripts or assets, while several quality-of-life and tactical ideas were inspired by community Steam Workshop mods for *Gates of Hell: Ostfront*:

- **[Auto Medic](https://steamcommunity.com/sharedfiles/filedetails/?id=2960496242)** and **[Auto Medic-AA-Artillery & Weather Switch](https://steamcommunity.com/sharedfiles/filedetails/?id=2829744930)** (Nikral晓杉同学), and **Auto Medic Plus** (Era [FR]): autonomous medic revives with threat checks and return-to-post behavior.
- **[Auto Resupply & Return](https://steamcommunity.com/sharedfiles/filedetails/?id=3814488828)** (Slayer): automatic ammo trips to nearby supply points with return to original position.
- **[AI simple modification](https://steamcommunity.com/sharedfiles/filedetails/?id=3253307216)** / **[I.A.E.M.](https://steamcommunity.com/sharedfiles/filedetails/?id=3225523571)** (222222): individual combat AI tweaks for smoke use, AT grenades, target priority, and cover reactions.
- **[Code:X AI Overhaul](https://steamcommunity.com/sharedfiles/filedetails/?id=3636883799)** (xFizzle) and **[Conquest Enhanced v2](https://steamcommunity.com/sharedfiles/filedetails/?id=2899823515)** (hawka & the CEv2 team): tactical squad posture, defensive smoke support, and smarter tank self-preservation.
- **[Tank/Shell Collision Optimization](https://steamcommunity.com/sharedfiles/filedetails/?id=3008573921)** (HOBOE): letting tanks push cleanly through fences, poles, and minor obstacles.

## Development

- [DEVELOPMENT.md](DEVELOPMENT.md): repo layout, build/lint/test commands, Ghidra, and game-update workflows.
- [AGENTS.md](AGENTS.md): coding-agent rules and multiplayer non-desync invariants.
