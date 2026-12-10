// Field mechanic: the decision (who is a mechanic, when he goes to a damaged vehicle).
#include "../../mods/field_mechanic_module.hpp"
#include <cstdio>

namespace p = goh::field_mechanic::policy;

int main() {
    // Every soldier's breed carries the mechanic ability at the ordinary rate: only a faster man is a mechanic.
    static_assert(!p::mechanic(true, goh::ai_support::ordinary_repair_rate) && p::mechanic(true, 1.f) &&
                  !p::mechanic(false, 1.f));
    // The man goes when he is idle on foot with a kit, belongs to no crew and has no enemy close.
    static_assert(p::man_ready(true, 1, false, false) && !p::man_ready(false, 1, false, false) &&
                  !p::man_ready(true, 0, false, false) && !p::man_ready(true, 1, true, false) &&
                  !p::man_ready(true, 1, false, true));
    // The vehicle: allowed by the repair module, with a damaged part nobody has taken, and in no fight.
    static_assert(p::vehicle_ready(true, 1, false) && !p::vehicle_ready(false, 1, false) &&
                  !p::vehicle_ready(true, 0, false) && !p::vehicle_ready(true, 1, true));
    // The module has its own switch, on by default.
    static_assert(goh::config::ModuleToggles{}.field_mechanic);
    std::puts("Field mechanic fixtures passed.");
    return 0;
}
