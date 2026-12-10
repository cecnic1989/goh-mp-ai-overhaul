# Field mechanic on build 26734796

Owner, 2026-12-09: "add auto repair (button) for mechanics where if a nearby vehicle is damaged and is
out of combat a mechanic repairs it (i.e. tank crew hops out or engineer)".

## What is built

`mods/field_mechanic_module.hpp`, called from `tu_tanks.cpp` after the tank auto-repair module's look at
each human. The player's own soldiers, single-player (`s::user_human`, the local player, `live_runtime`).

- A mechanic = a man whose mechanic ability has a rate above 0.5. Every breed carries the ability:
  ordinary men at 0.5, `pioneer_builder` at 1.0 (measured). Tank crewmen were not measured.
- He goes when he is idle on foot, carries a repair kit, is no member of a crew the tank auto-repair
  module has on its books, and sees no enemy within 25 m (`policy::man_ready`, `vehicle_ready`,
  offline-tested).
- The vehicle: his own player's, within 40 m, allowed by the repair module's own `safety()`, with a
  damaged part nobody has claimed (`Damage::free`), no order of its own, not under fire and with no
  hostile line of sight (`tank_under_fire`, `tank_hostile_los`). The nearest such.
- The order is the game's SmartRepair (`tank_auto_repair::detail::repair_order`), installed as the
  repair module installs it for a crew. Nothing else: the game picks the part, uses the kit and ends the order.
- Looked at every 2 s a man; after an assignment not again for 20 s.
- Log: `FIELD-MECHANIC ASSIGN`, and `FIELD-MECHANIC VEHICLE ... damaged parts a -> b`.

## Seen in game

`local-work/scenarios/fm.sh` (threat `damage` of `defend_threat.py`: a Panzer IV of the player's 15 m
behind the squads, left track broken by the mission, each squad's pioneer given three kits, no enemy).
Four runs, with and without a crew in the tank: the pioneer is assigned one second after the damage and
the track is whole again 53 s later. The crew stayed in the tank.

## Not built, not seen

- No button. Its switch is `field_mechanic` under `[modules]` (on by default); the repair modules'
  own switches still decide which vehicles may be worked on (`safety()`). The owner asked for a button;
  asked back whether one is wanted on top.
- "Tank crew hops out": the original mod sends a tank's crew out for a broken hull, or a broken track
  together with weapon damage, and other vehicles' crews for broken parts. A tank with only a broken
  track keeps its crew in (seen). Widening that is a change to the original's module: not done.
- Not seen: a fight nearby (the checks that stop him), a vehicle other than a tank, more than one
  damaged part, two mechanics at one vehicle, a mechanic who is fortified or on recon, what he does
  afterwards (on Hold Position the game walks a man back to where Hold was set; not looked at here).
- Light damage that breaks no part: whatever `inspect()` counts as damaged is repaired; not measured
  which damage that covers.
