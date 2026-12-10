// Infantry, support & tactical maneuver translation unit:
//   - Shared AI Support order guards (4 hooks)
//   - Auto-Smoke + Auto-Medic (15 hooks)
//   - Auto-Resupply (0 extra hooks)
//   - Tactical Infantry Movement & Cover (19 hooks, six of them also serve Defend position)
//   - Weapon swap (1 hook) and squad logistics (post-quant)
//   - Crush scanner and root hazard arbitration (3 hooks)
//   - Engine fixes (8 hooks) and lull reloading
//   - Tactical Objectives: Pursue & Cap (0 extra hooks)
//   - Defend position ("Fortify position"): a button press makes the selected men defend where they stand (0 hooks)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <utility>
#include <windows.h>

#include "ai_modules.hpp"
#include "config_and_log.hpp"
#include "combat_logistics_module.hpp"
#include "crush_avoidance_module.hpp"
#include "hit_the_dirt_module.hpp"
#include "squad_logistics_module.hpp"
#include "recrew_weapons_module.hpp"
#include "scavenge_module.hpp"
#include "engine_fixes_module.hpp"
#include "defend_position_module.hpp"
#include "recon_area_module.hpp"
#include "movement_recovery_module.hpp"
#include "tactical_objectives_module.hpp"

namespace goh::tu_infantry {

namespace {

bool g_SupportOk = false;
bool g_SmokeOk = false;
bool g_TacticalOk = false;

} // namespace

bool stage_hooks(runtime::Address base, const char* sha, HookCreateFn create, HookRemoveFn remove) {
    ai_support::log_sink = &log::sink_summary;
    g_SupportOk = ai_support::prepare_hooks(base, sha, true, create, remove);
    if (!g_SupportOk) {
        log::write(log::Level::error, "ERROR: ai_support::prepare_hooks failed");
    } else {
        log::write(log::Level::summary, "AI-Support 4 order/dtor hooks staged cleanly");
    }

    auto_smoke::log_sink = &log::sink_summary;
    g_SmokeOk = auto_medic::prepare_smoke_hooks(base, sha, true, create, remove);
    if (!g_SmokeOk) {
        log::write(log::Level::error, "ERROR: auto_medic::prepare_smoke_hooks failed");
    } else {
        log::write(log::Level::summary, "Auto-Smoke + Auto-Medic 15 hooks staged cleanly");
    }

    g_TacticalOk = tactical_infantry::prepare_hooks(base, sha, true, create, remove);
    if (!g_TacticalOk) {
        log::write(log::Level::error, "ERROR: tactical_infantry::prepare_hooks failed");
    } else {
        log::write(log::Level::summary, "Tactical Infantry 19 hooks staged cleanly");
    }

    const bool fixes_ok = engine_fixes::prepare_hooks(base, sha, create, remove);
    if (!fixes_ok) log::write(log::Level::error, "Engine fixes hook staging failed");
    const bool swap_ok = combat_logistics::prepare_hooks(base, sha, create, remove);
    if (!swap_ok) log::write(log::Level::error, "Weapon swap hook staging failed");
    const bool move_rec_ok = movement_recovery::init(base, sha);
    if (!move_rec_ok) log::write(log::Level::error, "Movement recovery initialization failed");
    const bool crush_ok = crush_avoidance::prepare_hooks(base, sha, create, remove);
    if (!crush_ok) log::write(log::Level::error, "Crush scanner and hazard priority hook staging failed");
    return g_SupportOk && g_SmokeOk && g_TacticalOk && fixes_ok && swap_ok && move_rec_ok && crush_ok;
}

void on_hooks_enabled(runtime::Address base) {
    tactical_objectives::reset();
    defend_position::reset();
    recon_area::reset();
    defend_position::role_of = [](runtime::Address a) {
        using Role = defend_position::policy::Role;
        using runtime::Address;
        if (auto_medic::is_medic_actor(a)) return Role::medic;
        bool at = false, mg = false, sniper = false, smg = false;
        const auto look = [&](Address item) {
            const Address def = item && runtime::read<int>(item, 0x48) > 0 ? runtime::read<Address>(item, 0x40) : 0;
            if (!def) return;
            classify::def_any_tag(def, [&](std::string_view tag) {
                at |= classify::is_at_weapon_tag(tag);
                mg |= tag == "mgun";
                sniper |= tag == "sniper";
                smg |= tag == "smg";
                return false;
            });
        };
        const Address box = ai_support::box(a);
        if (const auto items = ai_support::span(box, 0x10); items.valid(8, 1024))
            for (auto i = items.first; i != items.end; i += 8)
                if (const auto item = runtime::read<Address>(i); item && runtime::read<Address>(item, 0x30) == box)
                    look(item);
        look(target_prio::detail::hand_item(a));
        return at ? Role::at : mg ? Role::mg : sniper ? Role::sniper : smg ? Role::smg : Role::rifle;
    };
    defend_position::cover_order = tactical_infantry::defend_cover_order;
    // A cover place the defence's plan can use: it screens a man there from the threat (all-round:
    // from straight out of the centre) and is no bare hiding place outdoors. One test for the survey
    // and for "he is in cover already".
    static constexpr auto usable = [](const ai_support::World& w, const auto& d, ai_support::Vec3 here,
                                      bool hiding_outdoors, ai_support::Vec3 centre, ai_support::Vec3 threat,
                                      bool all_round) {
        return !hiding_outdoors &&
               tactical_infantry::defend_screened(
                   d, all_round ? defend_position::policy::outward(centre, here,
                                                                   defend_position::threat_range * w.length, threat)
                                : threat);
    };
    // The place as the plan sees it. `through`: square to the cover's edge (descriptor +0x38, +0x40:
    // its two ends in the world; for sandbags the edge runs along the bags, 0.4 to 1 m from the place),
    // on the threat's side.
    static constexpr auto place_of = [](const auto& d, ai_support::Vec3 here, ai_support::Vec3 centre,
                                        ai_support::Vec3 threat, bool all_round, float metre) {
        defend_position::policy::Place place{here, runtime::read<int>(d.ptr(), 0), true};
        const auto a = runtime::read<std::array<float, 2>>(d.ptr(), 0x38);
        const auto b = runtime::read<std::array<float, 2>>(d.ptr(), 0x40);
        const float ex = b[0] - a[0], ey = b[1] - a[1], len = std::hypot(ex, ey);
        if (std::isfinite(len) && len > .2f * metre) {
            const auto enemy = all_round ? defend_position::policy::outward(
                                               centre, here, defend_position::threat_range * metre, threat)
                                         : threat;
            const float side = (-ey * (enemy.x - here.x) + ex * (enemy.y - here.y)) < 0 ? -1.f : 1.f;
            place.through = {-ey / len * side, ex / len * side, 0};
        }
        return place;
    };
    defend_position::survey = [](const ai_support::World& w, runtime::Address actor, ai_support::Vec3 centre,
                                 ai_support::Vec3 threat, bool all_round, float radius,
                                 defend_position::policy::Place* out, unsigned max) {
        unsigned n = 0;
        tactical_infantry::defend_places(
            w, actor, centre, radius, [&](const auto& d, auto at, bool hiding_outdoors) {
                // Only what the plan can use is kept: in a town the unusable places would fill the list.
                if (n == max || !usable(w, d, {at.x, at.y, centre.z}, hiding_outdoors, centre, threat, all_round)) return;
                out[n++] = place_of(d, {at.x, at.y, centre.z}, centre, threat, all_round, w.length);
            });
        return n;
    };
    defend_position::at_cover = [](const ai_support::World& w, runtime::Address actor, ai_support::Vec3 centre,
                                   ai_support::Vec3 threat, bool all_round, float within,
                                   defend_position::policy::Place& place) {
        const auto here = ai_support::pos(actor);
        float nearest = within * w.length; // the place nearest him
        bool found = false;
        tactical_infantry::defend_places(w, actor, here, within, [&](const auto& d, auto at, bool hiding_outdoors) {
            const float off = std::hypot(at.x - here.x, at.y - here.y);
            if (off > nearest || !usable(w, d, {at.x, at.y, centre.z}, hiding_outdoors, centre, threat, all_round))
                return;
            place = place_of(d, {at.x, at.y, centre.z}, centre, threat, all_round, w.length);
            nearest = off, found = true;
        });
        return found;
    };
    defend_position::next_shell = hit_the_dirt::detail::next_shell;
    // The module's tick does not run on a client or with the toggle off: no post is answered for then.
    tactical_infantry::detail::keeps_place = [](runtime::Address actor) {
        if (!ai_support::host()) return false;
        return (defend_position::detail::post_count && config::active().modules.defend_position &&
                defend_position::keeps_place(actor)) ||
               (recon_area::detail::scout_count && config::active().modules.recon_area &&
                recon_area::keeps_place(actor));
    };
    tactical_infantry::detail::on_command = [](runtime::Address actor) {
        defend_position::on_command(actor);
        recon_area::on_command(actor);
    };
    tactical_infantry::detail::on_button = [](runtime::Address action, runtime::Address selected) {
        const int defend = config::active().modules.defend_position ? defend_position::button_lit(action, selected) : -1;
        return defend >= 0 || !config::active().modules.recon_area ? defend : recon_area::button_lit(action, selected);
    };
    tactical_infantry::detail::on_press = [](runtime::Address action, runtime::Address selection) {
        // Module off: the press is the game's, and nothing is kept for later.
        return (config::active().modules.defend_position && defend_position::pressed(action, selection)) ||
               (config::active().modules.recon_area && recon_area::pressed(action, selection));
    };
    // Recon area: the game's cover places and its own order to one that hides a man.
    recon_area::survey = [](const ai_support::World& w, runtime::Address, ai_support::Vec3 centre, float radius,
                            recon_area::policy::Place* out, unsigned max) {
        // Bushes are not places of the cover search (it offers kinds 1 to 8 only, seen on four maps):
        // they are scene entities, found by name. Kind 9 (a bush) for the module's rating.
        unsigned n = 0;
        ai_support::entities(w, [&](runtime::Address e) {
            if (n == max || ai_support::native_string(e + 0xF0).find("bush") == std::string_view::npos) return;
            const auto at = runtime::read<ai_support::Vec3>(e, 0x74);
            if (std::hypot(at.x - centre.x, at.y - centre.y) <= radius * w.length) out[n++] = {{at.x, at.y, at.z}, 9};
        });
        return n;
    };
    recon_area::hide_order = [](const ai_support::World& w, runtime::Address actor, ai_support::Vec3 spot, float radius,
                                bool (*taken)(ai_support::Vec3), ai_support::Vec3& found) {
        return tactical_infantry::recon_hide_order(
            w, actor, spot, radius, taken, [](int kind) { return recon_area::policy::hides(kind) != 0; }, found);
    };
    recon_area::fortified = [](runtime::Address actor) {
        const auto* p = defend_position::detail::post_of(actor);
        return p && !p->commanded && !p->stood_down;
    };
    // Recon pressed for a man in a Fortify position: the defence ends for him as its own second press
    // ends it (his place remembered, off the Hold Position it gave him). The Hold is lifted here and
    // now, so the recon reads the movement mode he had before the defence, not the defence's.
    recon_area::leave_fortify = [](runtime::Address actor) {
        auto* p = defend_position::detail::post_of(actor);
        if (!p || p->commanded || p->stood_down) return;
        const auto brain = runtime::read<runtime::Address>(actor, 0xdc8);
        if (!p->held_before && brain && ((runtime::read<unsigned>(brain, 0x398) >> 12) & 3) == 1)
            ai_support::native<void (*)(runtime::Address, int)>(0x91B980)(brain, 0);
        p->stood_down = true;
    };
    // The game's fire mode (brain+0x398 bits 10-11), stored as the game's own command for the panel
    // button stores it (0xB9A7FF: a masked store, nothing else). Only ever for the local player's own
    // men, at his press of the Recon button, in single-player, and given back when the recon ends.
    recon_area::set_fire_mode = [](runtime::Address actor, unsigned mode) {
        const auto brain = runtime::read<runtime::Address>(actor, 0xdc8);
        if (!brain || !ai_support::host() || runtime::is_host_emit(ai_support::base)) return;
        auto* flags = reinterpret_cast<std::uint32_t*>(brain + 0x398);
        *flags = (*flags & ~0xC00u) | ((mode & 3u) << 10);
    };
    defend_position::armour_seen = tactical_infantry::defend_armour_seen;
    defend_position::fights_armour = close_grenade::holds_ranged_at;
    // The mod's errands: the medic's work, a resupply trip, ammunition or a bandage carried to a
    // squadmate, scavenging, manning a gun.
    // A recon scout stays hidden: the field mechanic (built with the vehicle modules) asks here.
    ai_support::keeps_hidden = [](runtime::Address a) -> bool {
        return config::active().modules.recon_area && recon_area::detail::scout_of(a) != nullptr;
    };
    defend_position::on_errand = [](runtime::Address a) -> bool {
        return auto_medic::occupied(a) || auto_resupply::occupied(a) || squad_logistics::occupied(a) ||
               scavenge::detail::occupied(a) || recrew_weapons::detail::occupied(a) ||
               (ai_support::repairing && ai_support::repairing(a));
    };
    // 0 standing, 1 prone. Left alone when the chassis is not his own, or he is in that posture, on
    // his way to it or between postures (3) already: the same care hit_the_dirt takes with this setter.
    static constexpr auto posture = [](runtime::Address actor, int to) {
        const auto chassis = runtime::read<runtime::Address>(actor, 0xde0);
        if (!chassis || runtime::read<runtime::Address>(chassis, 0x10) != actor) return;
        const int now = runtime::read<int>(chassis, 0x2c), next = runtime::read<int>(chassis, 0x30);
        if (now == to || next == to || now == 3 || next == 3) return;
        if (const auto set = hit_the_dirt::detail::posture_setter(chassis)) set(chassis, to, 0);
    };
    // Only that the sighting is still in his own list. Not tactical_infantry's `target`: that one also
    // asks for an un-ignored enemy in view, and a player's command (seen with the old marker order) makes the
    // men ignore the enemies they were busy with; a man lying down often does not see his either.
    defend_position::engaged = [](runtime::Address actor, runtime::Address brain) -> runtime::Address {
        namespace pr = target_prio::detail;
        const auto sub = runtime::read<runtime::Address>(brain, 0x3b8);
        return pr::contains(pr::subjects(actor), sub) ? sub : 0;
    };
    defend_position::view = [](const ai_support::World& w, runtime::Address actor, ai_support::Vec3 at,
                               ai_support::Vec3 dir) -> unsigned {
        namespace pr = target_prio::detail;
        namespace policy = defend_position::policy;
        if (!ai_support::ground(w, at)) return 0; // water, or off the map
        const pr::Vec3 from{at.x, at.y, at.z + policy::view_eye * w.length};
        // The scene query leaves out its owner: the scout, for the length of these rays.
        const auto owner = std::exchange(pr::scope.actor, actor);
        unsigned clear = 0, bit = 0; // one bit a ray, see policy::view_worth
        for (const float turn : policy::view_fan) {
            const float c = std::cos(turn), s = std::sin(turn);
            const ai_support::Vec3 way{dir.x * c - dir.y * s, dir.x * s + dir.y * c, 0};
            for (const float range : policy::view_ranges) {
                ai_support::Vec3 mark{at.x + way.x * range * w.length, at.y + way.y * range * w.length, at.z};
                // Over water or off the map the mark keeps the spot's own height. Such a ray still counts
                // for the must-see rule (straight ahead, the first three ranges), as it always has, but
                // not towards the spot's worth: empty space beyond the map edge is no view.
                const bool grounded = ai_support::ground(w, mark);
                const pr::Vec3 to{mark.x, mark.y, mark.z + policy::view_mark * w.length};
                // Men and soft things (a hedge, a wooden fence) do not count as in the way.
                if ((grounded || bit < 3) && pr::segment({0, 0, 0, 0, from, to, false}, nullptr, true))
                    clear |= 1u << bit;
                ++bit;
            }
        }
        pr::scope.actor = owner;
        return clear;
    };
    // Upstairs windows. A house's wall pieces are entities of their own, linked to the house (link node
    // at +0x560, its parent at +0x08), each with a placer (+0x568) whose seats are the windows: the
    // layout the vehicle modules read (stride 0x298; resolved bone +0x240; flags +0x248, 0x200 = free;
    // occupant +0x280; reservation +0x290). The bone's matrix is at +0xA8: its X axis points out of
    // the window, its position follows at +0xCC (measured on dutch_mod07: the east wall's windows
    // have X = (1 0 0), the north wall's (0 -1 0)).
    static constexpr auto window_seats = [](runtime::Address piece) -> ai_support::Span {
        if (auto_smoke::has_actor(piece)) return {};
        const auto node = runtime::read<runtime::Address>(piece, 0x560);
        const auto placer = runtime::read<runtime::Address>(piece, 0x568);
        if (!runtime::is_plausible_ptr(node) || !runtime::is_plausible_ptr(placer) ||
            !runtime::read<runtime::Address>(node, 0x08) || runtime::read<runtime::Address>(placer, 0x40) != piece)
            return {};
        const auto seats = ai_support::span(placer, 0x28);
        return seats.first && seats.valid(0x298, 64) ? seats : ai_support::Span{};
    };
    static constexpr auto window_free = [](runtime::Address seat) {
        return runtime::read<runtime::Address>(seat, 0x240) && runtime::read<unsigned>(seat, 0x248) == 0x200 &&
               !runtime::read<runtime::Address>(seat, 0x280) && !runtime::read<runtime::Address>(seat, 0x290);
    };
    defend_position::windows = [](const ai_support::World& w, ai_support::Vec3 centre, float within,
                                  ai_support::Vec3 facing, defend_position::Window* out, unsigned max) -> unsigned {
        unsigned n = 0;
        const bool any_side = facing.x == 0.f && facing.y == 0.f;
        ai_support::entities(w, [&](runtime::Address piece) {
            // A piece further off than this has no window in reach.
            const auto origin = ai_support::pos(piece);
            if (n == max || std::hypot(origin.x - centre.x, origin.y - centre.y) > (within + 30.f) * w.length) return;
            const auto seats = window_seats(piece);
            unsigned index = 0;
            for (auto seat = seats.first; seat != seats.end && n < max; seat += 0x298, ++index) {
                if (!window_free(seat)) continue;
                const auto bone = runtime::read<runtime::Address>(seat, 0x240);
                const auto outward = runtime::read<ai_support::Vec3>(bone, 0xA8);
                const auto at = runtime::read<ai_support::Vec3>(bone, 0xCC);
                ai_support::Vec3 below = at;
                if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z) ||
                    !std::isfinite(outward.x) || !std::isfinite(outward.y) ||
                    std::hypot(at.x - centre.x, at.y - centre.y) > within * w.length ||
                    !ai_support::ground(w, below) ||
                    at.z - below.z < defend_position::policy::upstairs_from * w.length ||
                    (!any_side &&
                     outward.x * facing.x + outward.y * facing.y < defend_position::policy::window_arc))
                    continue;
                out[n++] = {ai_support::identity(piece), index, at};
            }
        });
        return n;
    };
    defend_position::window_order = [](const ai_support::World& w, const defend_position::Window& window)
        -> runtime::Address {
        const auto piece = ai_support::resolve(w, window.piece);
        const auto seats = window_seats(piece);
        const auto seat = seats.first + std::size_t{window.seat} * 0x298;
        if (!piece || !seats.first || seat >= seats.end || !window_free(seat)) return 0;
        return ai_support::native<runtime::Address (*)(runtime::Address, runtime::Address, runtime::Byte)>(
            runtime::table().fn.board_order)(piece, seat, 0);
    };
    defend_position::stand_up = [](runtime::Address actor) { posture(actor, 0); };
    defend_position::go_prone = [](runtime::Address actor) { posture(actor, 1); };
    defend_position::crouch = [](runtime::Address actor) { posture(actor, 2); };
    recon_area::stand_up = [](runtime::Address actor) { posture(actor, 0); };
    recon_area::go_prone = [](runtime::Address actor) { posture(actor, 1); };
    recon_area::crouch = [](runtime::Address actor) { posture(actor, 2); };
    const runtime::Address master_ptr = runtime::read<runtime::Address>(base, runtime::table().glob.master_client);
    const runtime::Byte local_pl = runtime::read<runtime::Byte>(base, runtime::table().glob.local_player);
    const auto route = auto_smoke::vehicle::vehicle_control_route(base, master_ptr, local_pl);
    log::write(log::Level::summary, "Auto-Smoke vehicle route check: master=0x%llx localPl=%u routeCtx=0x%llx",
               static_cast<unsigned long long>(master_ptr), static_cast<unsigned>(local_pl),
               static_cast<unsigned long long>(route.context));
}

void begin_shutdown() noexcept {
    recrew_weapons::begin_shutdown();
    scavenge::begin_shutdown();
    movement_recovery::begin_shutdown();
    squad_logistics::begin_shutdown();
    tactical_objectives::shutdown();
}

bool drain_quiescence() {
    ai_support::accepting.store(false, std::memory_order_release);
    const auto drained = [] {
        return ai_support::quiescent() && auto_medic::quiescent() && squad_logistics::quiescent() &&
               recrew_weapons::quiescent() && scavenge::quiescent() && movement_recovery::quiescent();
    };
    for (int wait = 0; wait < 20 && !drained(); ++wait) {
        Sleep(10);
    }
    return drained();
}

void deactivate() noexcept {
    tactical_objectives::shutdown();
    crush_avoidance::deactivate();
    movement_recovery::deactivate();
    combat_logistics::deactivate();
    engine_fixes::deactivate();
    ai_support::deactivate();
    auto_smoke::deactivate();
    tactical_infantry::deactivate();
}

std::uint32_t inflight_count() noexcept {
    return crush_avoidance::inflight_count() + movement_recovery::inflight_count() +
           combat_logistics::inflight_count() + engine_fixes::inflight_count() + ai_support::inflight_count() +
           auto_smoke::inflight_count() + tactical_infantry::inflight_count();
}

void with_actor_quant(runtime::Address actor, ActorQuantNextFn next, void* ctx) {
    auto_smoke::ActorQuantScope smoke_scope(actor);
    ai_support::ActorQuantScope support_scope(actor);
    if (!runtime::actor_ai_allowed(actor)) {
        next(actor, ctx);
        return;
    }
    const auto support_actor_id = (runtime::global_accepting.load(std::memory_order_acquire) && ai_support::base &&
                                   ai_support::live_entity(actor))
                                      ? ai_support::identity(actor)
                                      : ai_support::Identity{};

    next(actor, ctx);

    ai_support::World world{};
    if (!runtime::global_accepting.load(std::memory_order_acquire) || !support_actor_id.ptr ||
        !ai_support::callback(actor, world))
        return;
    // These native order/inventory boundaries can synchronously remove or replace the actor.
    const auto present = [&] {
        return ai_support::resolve(world, support_actor_id) && runtime::actor_ai_allowed(actor);
    };
    if (!present()) return;
    if (config::active().modules.defend_position) {
        // Default 47: shells, armour, losses, foxholes and engineer works on (not the tent). [testing] defend_react in the INI chooses others.
        const auto react = config::active().defend_react;
        defend_position::react_shells = react & 1;
        defend_position::react_armour = react & 2;
        defend_position::react_losses = react & 4;
        defend_position::dig_foxholes = react & 8;
        defend_position::raise_tent = react & 16;
        defend_position::engineer_works = react & 32;
        defend_position::tick(world, actor);
        if (!present()) return;
    }
    if (config::active().modules.recon_area) {
        recon_area::tick(world, actor);
        if (!present()) return;
    }
    if (config::active().modules.hit_the_dirt && (runtime::read<runtime::Byte>(actor, 0x30) & 4)) {
        hit_the_dirt::on_human_post_quant(world, actor);
        if (!present()) return;
    }
    auto_medic::tick(actor);
    if (!present()) return;
    squad_logistics::tick(actor);
    if (!present()) return;
    recrew_weapons::tick(actor);
    if (!present()) return;
    auto_resupply::tick(actor);
    if (!present()) return;
    scavenge::tick(actor);
    if (!present()) return;
    tactical_objectives::tick(actor, close_grenade::is_busy(world, actor));
    const auto& modules = config::active().modules;
    if (modules.engine_fixes && modules.lull_reload && present()) engine_fixes::on_human_post_quant(world, actor);
    if (present()) movement_recovery::on_actor_post_quant(actor);
}

double vehicle_hull_health(runtime::Address actor) {
    auto_smoke::vehicle::Observation body{};
    auto_smoke::vehicle::usableBody(actor, body);
    return body.hullHealth >= 0 ? body.hullHealth : std::numeric_limits<double>::quiet_NaN();
}

FieldSupportStats field_support_stats() noexcept {
    return {recrew_weapons::stat_recrews.load(std::memory_order_relaxed),
            scavenge::stat_rearm.load(std::memory_order_relaxed),
            scavenge::stat_heavy_pickup.load(std::memory_order_relaxed),
            scavenge::stat_corpse_loot.load(std::memory_order_relaxed)};
}

Stats snapshot_stats() noexcept {
    Stats s{};
    s.crush_escapes = crush_avoidance::stat_crush_escapes;
    s.hazard_priorities = crush_avoidance::stat_hazard_priorities;
    s.smoke_veh = auto_smoke::stat_veh_smoke;
    s.smoke_inf = auto_smoke::stat_inf_smoke;
    s.smoke_med = auto_smoke::stat_med_smoke;
    s.smoke_off = auto_smoke::stat_off_smoke;
    s.smoke_rel = auto_smoke::stat_inf_released;
    s.med_claim = auto_medic::stat_claims;
    s.med_fetch = auto_medic::stat_fetches;
    s.med_smoke = auto_medic::stat_smokes;
    s.med_rev = auto_medic::stat_revives;
    s.med_backoff = auto_medic::stat_patient_backoffs;
    s.sup_trip = auto_resupply::stat_trips;
    s.sup_refill = auto_resupply::stat_refilled;
    s.tact_ord = tactical_infantry::stat_issued();
    s.overflow_cover = tactical_infantry::stat_overflow_cover.load(std::memory_order_relaxed);
    s.dismount_spread = tactical_infantry::stat_dismount_spread.load(std::memory_order_relaxed);
    s.cooldown_cover = tactical_infantry::stat_cooldown_cover.load(std::memory_order_relaxed);
    s.obj_pursue = tactical_objectives::stat_pursues();
    s.obj_cap = tactical_objectives::stat_caps();
    s.defend_posts = defend_position::stat_posts.load(std::memory_order_relaxed);
    s.defend_moves = defend_position::stat_moves.load(std::memory_order_relaxed);
    s.fast_swaps = combat_logistics::stat_fast_swaps;
    s.missile_holds = combat_logistics::stat_missile_holds;
    s.squad_ammo = squad_logistics::stat_ammo;
    s.squad_bandages = squad_logistics::stat_bandages;
    s.scavenge = squad_logistics::stat_scavenge;
    s.heal = engine_fixes::stats.heal;
    s.burn = engine_fixes::stats.burn;
    s.kit = engine_fixes::stats.kit;
    s.window = engine_fixes::stats.window;
    s.stance = engine_fixes::stats.stance;
    s.reload = engine_fixes::stats.reload;
    s.board = engine_fixes::stats.board;
    s.eligible = engine_fixes::stats.eligible;
    s.allegiance_veto = engine_fixes::stats.allegiance_veto;
    s.towed_gun_suppress = engine_fixes::stats.towed_gun_suppress;
    const auto mr = movement_recovery::snapshot_stats();
    s.move_nudge = mr.nudges;
    s.move_resume = mr.resumed;
    s.move_abort = mr.aborted;
    return s;
}

void after_hooks_removed() {
    defend_position::reset(); // its orders are watched by ai_support, which is torn down below
    recon_area::reset();
    scavenge::after_hooks_removed();
    recrew_weapons::after_hooks_removed();
    crush_avoidance::after_hooks_removed();
    movement_recovery::after_hooks_removed();
    squad_logistics::after_hooks_removed();
    combat_logistics::after_hooks_removed();
    engine_fixes::after_hooks_removed();
    tactical_objectives::after_hooks_removed();
    tactical_infantry::after_hooks_removed();
    auto_resupply::after_hooks_removed();
    if (g_SmokeOk) auto_medic::after_hooks_removed();
    if (g_SupportOk) ai_support::after_hooks_removed();
    g_SupportOk = g_SmokeOk = g_TacticalOk = false;
}

bool runtime_allowed_flag() noexcept {
    return tactical_infantry::runtime_allowed && engine_fixes::runtime_allowed && combat_logistics::runtime_allowed &&
           squad_logistics::runtime_allowed && movement_recovery::runtime_allowed && crush_avoidance::runtime_allowed &&
           hit_the_dirt::runtime_allowed && recrew_weapons::runtime_allowed && scavenge::runtime_allowed;
}

} // namespace goh::tu_infantry
