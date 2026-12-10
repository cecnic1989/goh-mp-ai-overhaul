#pragma once

// Field mechanic (player's soldiers, single-player): an idle mechanic on foot who carries a repair kit
// goes to a damaged vehicle of his own player nearby and repairs it, when neither he nor the vehicle is
// in a fight. It adds nothing of its own to the repair: the order is the game's SmartRepair, issued as
// the tank auto-repair module issues it to a crew, and that module's own checks decide whether the
// vehicle may be worked on and which parts are still free. Crews that repair their own vehicle are that
// module's business and are left to it; a man of such a crew is never taken.
//
// A mechanic is a man who repairs faster than an ordinary soldier (every breed carries the mechanic
// ability on this build: ordinary men at rate 0.5, a pioneer at 1.0).

#include "tank_auto_repair_module.hpp"

namespace goh::field_mechanic {
namespace tar = goh::tank_auto_repair;
namespace s = goh::ai_support;
using runtime::Address;

namespace policy {
inline constexpr float ordinary_rate = .5f; // an ordinary soldier's repair rate
inline constexpr float reach_metres = 40.f; // how far a mechanic goes for a vehicle
inline constexpr float clear_metres = 25.f; // no enemy in view this close to the mechanic
inline constexpr float look_seconds = 2.f, again_seconds = 20.f;
// The whole decision, for the offline test.
constexpr bool goes(bool mechanic, bool idle_on_foot, int kits, bool crew_of_a_vehicle, bool enemy_close,
                    bool vehicle_safe, int free_damage, bool vehicle_in_fight) {
    return mechanic && idle_on_foot && kits > 0 && !crew_of_a_vehicle && !enemy_close && vehicle_safe &&
           free_damage > 0 && !vehicle_in_fight;
}
constexpr bool mechanic(bool has_ability, float rate) { return has_ability && rate > ordinary_rate; }
} // namespace policy

inline std::atomic<unsigned> stat_assigned{};

namespace detail {
struct Seen {
    unsigned mid{};
    std::uint32_t looked{}, sent{};
    s::Identity vehicle{}; // the one he was sent to
    int damage{-1};        // its damaged parts when last looked at (verbose log only)
};
inline std::array<Seen, 128> seen{}; // game thread only
} // namespace detail

// Called after the tank auto-repair module's own look at this actor, on the same thread.
inline void tick(Address actor) {
    using namespace tar;
    using namespace tar::detail;
    Guard guard;
    if (!active.load() || !actor || !(read<Byte>(actor, 0x30) & 4) || runtime::is_quant_worker(base) ||
        runtime::is_remote_client(base) || !runtime::actor_ai_allowed(actor))
        return;
    World w{};
    if (!serial_world(w) || !s::live_runtime(w)) return;
    // The player's own soldiers only.
    if (!s::user_human(actor) || s::owner(actor) != read<Byte>(w.base, runtime::table().glob.local_player)) return;
    const unsigned mid = read<unsigned>(actor, 0xC0);
    auto& mine = detail::seen[mid % detail::seen.size()];
    if (mine.mid != mid) mine = {mid};
    if (mine.looked && w.now - mine.looked < w.duration(policy::look_seconds)) return;
    mine.looked = w.now;
    // For the log: how the vehicle he was sent to comes along.
    if (log::enabled(log::Level::verbose) && mine.sent)
        if (const Address v = s::resolve(w, mine.vehicle)) {
            Damage now{};
            if (inspect(v, now) && now.total != mine.damage) {
                log::write(log::Level::verbose, "FIELD-MECHANIC VEHICLE man=%u vehicle=%u damaged parts %d -> %d", mid,
                           read<unsigned>(v, 0xC0), mine.damage, now.total);
                mine.damage = now.total;
            }
        }
    if (mine.sent && w.now - mine.sent < w.duration(policy::again_seconds)) return;
    const Skill skilled = skill(actor);
    Tank* crewed = nullptr;
    const bool is_mechanic = policy::mechanic(skilled.mechanic, skilled.rate);
    if (!is_mechanic) return; // nearly every man: nothing more is read for him
    const bool idle_on_foot = !(read<unsigned>(actor, 0x1C0) & (1u << 28)) && ready(actor) && s::free_slot(actor);
    const int kits = carried(actor);
    const bool crew = member(actor, crewed) != nullptr;
    const bool enemy_close = s::visible_near(actor, policy::clear_metres * w.length);
    if (!policy::goes(is_mechanic, idle_on_foot, kits, crew, enemy_close, true, 1, false)) return;
    Address best = 0;
    float best_distance = 0;
    const auto here = s::pos(actor);
    s::actors(w, [&](Address v) {
        if (!(read<Byte>(v, 0x30) & 8) || s::owner(v) != s::owner(actor) ||
            !s::within(here, s::pos(v), policy::reach_metres * w.length))
            return;
        Damage damage{};
        // A vehicle with an order of its own is about to drive off.
        const bool safe = safety(v) && s::free_slot(v) && inspect(v, damage);
        if (!policy::goes(is_mechanic, idle_on_foot, kits, crew, enemy_close, safe, damage.free,
                          safe && (tank_under_fire(v, w) || tank_hostile_los(v, w))))
            return;
        const float distance = s::smoke::distance2(here, s::pos(v));
        if (!best || distance < best_distance) best = v, best_distance = distance;
    });
    if (!best) return;
    const auto order = native<Address (*)(Address, float)>(0x915070)(best, skilled.rate);
    if (!install(actor, order)) return;
    mine.sent = w.now;
    mine.vehicle = s::identity(best);
    {
        Damage at_start{};
        mine.damage = inspect(best, at_start) ? at_start.total : -1;
    }
    const auto n = ++stat_assigned;
    log::write(log::Level::verbose, "FIELD-MECHANIC ASSIGN #%u: man=%u vehicle=%u rate=%.2f kits=%d", n, mid,
               read<unsigned>(best, 0xC0), static_cast<double>(skilled.rate), kits);
}
} // namespace goh::field_mechanic
