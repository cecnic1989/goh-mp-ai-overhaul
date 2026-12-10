// Field mechanic: the decision (who is a mechanic, when he goes to a damaged vehicle).
#include "../../mods/field_mechanic_module.hpp"
#include <cstdio>

namespace p = goh::field_mechanic::policy;

int main() {
    // Every soldier's breed carries the mechanic ability at rate 0.5: only a faster man is a mechanic.
    static_assert(!p::mechanic(true, .5f) && p::mechanic(true, 1.f) && !p::mechanic(false, 1.f));
    // He goes when everything holds...
    static_assert(p::goes(true, true, 1, false, false, true, 1, false));
    // ...and not when he is no mechanic, is busy or mounted, has no kit, belongs to a vehicle's crew, has
    // an enemy close, the vehicle may not be worked on, every damaged part is taken, or it is in a fight.
    static_assert(!p::goes(false, true, 1, false, false, true, 1, false) && !p::goes(true, false, 1, false, false, true, 1, false) &&
                  !p::goes(true, true, 0, false, false, true, 1, false) && !p::goes(true, true, 1, true, false, true, 1, false) &&
                  !p::goes(true, true, 1, false, true, true, 1, false) && !p::goes(true, true, 1, false, false, false, 1, false) &&
                  !p::goes(true, true, 1, false, false, true, 0, false) && !p::goes(true, true, 1, false, false, true, 1, true));
    std::puts("Field mechanic fixtures passed.");
    return 0;
}
