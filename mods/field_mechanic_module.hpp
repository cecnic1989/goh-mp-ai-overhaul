#pragma once

// Field mechanic (player's soldiers, single-player): an idle mechanic on foot who carries a repair kit
// goes to a damaged vehicle of his own player nearby and repairs it, when neither he nor the vehicle is
// in a fight. It adds nothing of its own to the repair: the order is the game's SmartRepair, as the tank
// auto-repair module gives it to a crew (`repair_order`), and that module's own checks decide whether
// the vehicle may be worked on and which parts are still free. Crews that repair their own vehicle are
// that module's business and are left to it; a man of such a crew is never taken.
//
// A mechanic is a man who repairs faster than an ordinary soldier (`s::ordinary_repair_rate`).

#include "tank_auto_repair_module.hpp"

namespace goh::field_mechanic {
namespace tar = goh::tank_auto_repair;
namespace s = goh::ai_support;
using runtime::Address;

namespace policy {
inline constexpr float reach_metres = 40.f; // how far a mechanic goes for a vehicle
inline constexpr float clear_metres = 25.f; // no enemy in view this close to the mechanic
inline constexpr float look_seconds = 2.f, again_seconds = 20.f;
constexpr bool mechanic(bool has_ability, float rate) { return has_ability && rate > s::ordinary_repair_rate; }
// The man: free to go?
constexpr bool man_ready(bool idle_on_foot, int kits, bool crew_of_a_vehicle, bool enemy_close) {
    return idle_on_foot && kits > 0 && !crew_of_a_vehicle && !enemy_close;
}
// The vehicle: work to do, and quiet enough to do it?
constexpr bool vehicle_ready(bool may_be_worked_on, int free_damage, bool in_fight) {
    return may_be_worked_on && free_damage > 0 && !in_fight;
}
} // namespace policy

inline std::atomic<unsigned> stat_assigned{};

namespace detail {
// When each man was last looked at, by the low bits of his actor id. Two men who share a row are both
// looked at more often than they need to be, nothing worse.
struct Looked {
    unsigned mid{};
    std::uint32_t when{};
};
inline std::array<Looked, 1024> looked{}; // game thread only
// The men sent to a vehicle, by exact id. A full table gives up its oldest row.
struct Sent {
    unsigned mid{};
    std::uint32_t when{};
    s::Identity vehicle{};
    int damage{-1}; // its damaged parts when last looked at (verbose log only: the proof of a repair)
};
inline std::array<Sent, 16> sent{};
inline Sent* sent_to(unsigned mid) {
    for (auto& row : sent)
        if (row.when && row.mid == mid) return &row;
    return nullptr;
}
} // namespace detail

// Is this man at a vehicle for us right now? (For the modules that keep men at a place: an errand.)
// Read from the infantry modules' side too; the rows are plain values.
inline bool occupied(Address actor) {
    using namespace tar;
    using namespace tar::detail;
    if (!active.load() || !actor || !(read<Byte>(actor, 0x30) & 4)) return false;
    const auto* row = field_mechanic::detail::sent_to(read<unsigned>(actor, 0xC0));
    World w{};
    const Address vehicle = row && sim::world(base, w) ? s::resolve(w, row->vehicle) : 0;
    if (!vehicle) return false;
    const Orders now = orders(actor, vehicle);
    return now.smart || now.repair || now.exchange;
}

// Called after the tank auto-repair module's own look at this actor, on the same thread.
inline void tick(Address actor) {
    using namespace tar;
    using namespace tar::detail;
    namespace fd = field_mechanic::detail;
    Guard guard;
    // The player's own soldiers only: everybody else leaves here.
    if (!active.load() || !actor || !s::user_human(actor) || runtime::is_quant_worker(base) ||
        runtime::is_remote_client(base) || !runtime::actor_ai_allowed(actor))
        return;
    World w{};
    if (!serial_world(w) || !s::live_runtime(w) ||
        s::owner(actor) != read<Byte>(w.base, runtime::table().glob.local_player))
        return;
    const unsigned mid = read<unsigned>(actor, 0xC0);
    auto& seen = fd::looked[mid % fd::looked.size()];
    if (seen.mid == mid && sim::recent(w, seen.when, policy::look_seconds)) return;
    seen = {mid, w.now};
    fd::Sent* mine = fd::sent_to(mid);
    // For the log: how the vehicle he was sent to comes along.
    if (mine && log::enabled(log::Level::verbose))
        if (const Address v = s::resolve(w, mine->vehicle)) {
            Damage now{};
            if (inspect(v, now) && now.total != mine->damage) {
                log::write(log::Level::verbose, "FIELD-MECHANIC VEHICLE man=%u vehicle=%u damaged parts %d -> %d", mid,
                           read<unsigned>(v, 0xC0), mine->damage, now.total);
                mine->damage = now.total;
            }
        }
    if (mine && sim::recent(w, mine->when, policy::again_seconds)) return;
    const Skill skilled = skill(actor);
    if (!policy::mechanic(skilled.mechanic, skilled.rate)) return; // nearly every man: nothing more is read
    if (s::keeps_hidden && s::keeps_hidden(actor)) return; // a recon scout stays in his hiding place
    Tank* crewed = nullptr;
    const int kits = carried(actor);
    // (`ready`: on foot, alive, no order and none of the player's.)
    if (!policy::man_ready(ready(actor) && s::free_slot(actor), kits, member(actor, crewed) != nullptr,
                           s::visible_near(actor, policy::clear_metres * w.length)))
        return;
    Address best = 0;
    float best_distance = 0;
    int best_damage = 0;
    const auto here = s::pos(actor);
    s::actors(w, [&](Address v) {
        if (!(read<Byte>(v, 0x30) & 8) || s::owner(v) != s::owner(actor)) return;
        const float distance = sim::distance2(here, s::pos(v));
        const float reach = policy::reach_metres * w.length;
        if (distance > reach * reach || (best && distance >= best_distance)) return;
        Damage damage{};
        // A vehicle with an order of its own is about to drive off; one whose crew the repair module
        // has out at work is theirs (it shares the parts among them, and would not know of this man).
        if (!safety(v) || !s::free_slot(v) || has_active_episode(v) || !inspect(v, damage)) return;
        if (!policy::vehicle_ready(true, damage.free, tank_under_fire(v, w) || tank_hostile_los(v, w))) return;
        best = v, best_distance = distance, best_damage = damage.total;
    });
    if (!best || !install(actor, repair_order(best, skilled.rate))) return;
    if (!mine) { // a free row, or the oldest
        mine = &fd::sent[0];
        for (auto& row : fd::sent)
            if (!row.when || row.when < mine->when) mine = &row;
    }
    *mine = {mid, w.now, s::identity(best), best_damage};
    const auto n = ++stat_assigned;
    log::write(log::Level::verbose, "FIELD-MECHANIC ASSIGN #%u: man=%u vehicle=%u rate=%.2f kits=%d", n, mid,
               read<unsigned>(best, 0xC0), static_cast<double>(skilled.rate), kits);
}
} // namespace goh::field_mechanic
