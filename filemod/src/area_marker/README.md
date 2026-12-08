# Area marker (parked)

The ring a player places with a click or a drag, used by Fortify position until it became a plain
toggle. Not built into the file mod. Kept for a later order that sends men somewhere (an advance,
a search of a circle). The DLL side is `mods/area_marker.hpp`.

To use it again the build has to: append `fortify.append.set` to the vanilla
`interface/action/fortify.set`, ship `defend_zone.def` with a copy of the vanilla `medic_zone.mdl`
under `entity/service/pointer/`, add the action to the `fortification` preset in
`set/breed/presets/perks/skills.inc`, and give it a panel button. Commit 7b3e370 has a build script
that does all four.
