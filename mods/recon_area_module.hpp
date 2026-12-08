#pragma once

#include "ai_support_26734796.hpp"
#include <cstdio>
#include <limits>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>

// Recon area: the selected men scout the ground around them without being seen. A toggle, like Fortify
// position (the companion file mod adds the button, action "recon_area"). While it is on:
// - they fire only when fired on (the game's Return Fire mode, given back when it ends);
// - they spread over the area, as far from one another as it allows, each to a place that hides him
//   and lets him see (a bush, a fold in the ground) or, where there is none, a spot in the open,
//   where he lies down;
// - with an enemy near a man lies down and keeps still; one in the open goes behind something that
//   hides him, if there is such a thing close by and the enemy is not too near, and comes back when
//   it has been calm for a while;
// - a move order of the player's is followed as it is (upright, the game's own walk), but a man goes
//   to ground while an enemy is near, and where the men stop they spread out and hide again.
// It ends at a second press, or for a man the player takes under direct control or puts in a Fortify
// position. Only the local player's own selected men; single-player only.
// Build contract: research/notes/recon-area-26734796.md.
namespace goh::recon_area {
namespace s = ai_support;
using runtime::Address;
using runtime::Byte;
using runtime::Tick;
using s::read;

// The name of the button's action (filemod/src/recon_area.set: the file's name).
inline constexpr char action_name[] = "recon_area";
inline std::atomic<unsigned> stat_presses{}, stat_scouts{}, stat_hides{}, stat_alarms{};

namespace policy {
using s::Vec3;
// The area: a circle round the middle of the men, `per_man` metres of radius for each, within limits.
inline constexpr float per_man = 30.f, radius_least = 60.f, radius_most = 160.f;
constexpr float radius_for(unsigned men) {
    const float r = per_man * static_cast<float>(men);
    return r < radius_least ? radius_least : r > radius_most ? radius_most : r;
}
// How well a cover place hides a man (the game's cover kinds): 3 a bush (9 stand, 10 squat, 11 lie),
// 2 a fold in the ground (12), 1 behind something tall (6, 7: he sees nothing from there), 0 not at all.
constexpr int hides(int kind) { return kind >= 9 && kind <= 11 ? 3 : kind == 12 ? 2 : kind == 6 || kind == 7 ? 1 : 0; }
struct Place {
    Vec3 at{};
    int kind{};
};
struct Spot {
    Vec3 at{};
    bool hidden{}; // a place that hides him; else a spot in the open
};
// Men no closer than this to one another; an enemy this near sends a man to ground, and he gets up
// again when none has been that near for `calm_seconds`.
inline constexpr float apart = 20.f, alarm = 60.f, calm_seconds = 10.f;
inline float distance(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y); }
// The spots for `n` men: spread as widely as the area allows. Each next spot is the candidate farthest
// from every spot chosen so far (the first: nearest the centre); a hiding place counts as `bonus`
// times farther than it is, so the men end up in the bushes where there are bushes and still cover
// the ground where there are none. Candidates: the places that hide a man and let him see (`watches`),
// and open spots on a spiral through the area. A place behind something tall is no place to scout
// from: it is where a man in the open goes while an enemy is near (`refuge_within`, and only when
// that enemy is farther than `too_near`: a man who gets up under his nose is seen).
inline constexpr float bonus = 2.5f, refuge_within = 12.f, too_near = 30.f;
constexpr bool watches(int kind) { return hides(kind) >= 2; }
// The way to a spot. With no enemy known within `aware` metres for `contact_seconds` a man walks
// straight there. Otherwise he goes in bounds: to the hiding place that takes him farthest towards
// his spot, `hop_least` to `hop_most` metres away (none: `hop_open` metres across the open), sits
// there for a few seconds, and goes on; while an enemy is near he stays where he is.
inline constexpr float aware = 150.f, contact_seconds = 60.f, hop_least = 10.f, hop_most = 40.f, hop_open = 30.f,
                       hop_gain = 8.f, hop_from = 45.f, wait_most = 45.f, duck_within = 15.f;
// Breaking contact: a scout an enemy within `spotted_within` metres sees falls back to a hiding place
// at least `back_gain` metres farther from that enemy, within `back_most` metres, and returns to
// his spot when it is calm. Not on Open Fire: a man the player lets fight stays.
inline constexpr float spotted_within = 50.f, back_gain = 10.f, back_most = 40.f, spotted_seconds = 4.f;
// After a fall-back he stays away until it has been calm for `away_seconds` (the enemy that saw him
// may still stand there, unseen by him). From his `breaks_most`-th fall-back in one posting the bush he
// fell back to is his place: no more walking back to where he keeps being seen.
inline constexpr float away_seconds = 45.f;
// In his bush when it is calm: lying (true) or crouching (false). Lying: the game spots a man who stands
// or squats from 100 m and one who lies from 50 m (set/vision/spotting.inc, "spot_human": stand 100,
// squat 100, crawl 50; with the stealth skill 50 / 50 / 25 when still). Squatting buys nothing.
inline constexpr bool bush_prone = true;
// An enemy that has him as its target (it is shooting at him, or about to) counts as having seen him
// from this far: fire from beyond `spotted_within` moves him too.
inline constexpr float engaged_within = 150.f;
// A spot that cannot be reached (the map's edge, water): the nearest bush within this instead.
inline constexpr float respot_within = 60.f;
// A scout who knows of an enemy within this crawls his bounds instead of running them.
inline constexpr float sneak_within = 120.f;
inline constexpr unsigned breaks_most = 2, breaks_stop = 4; // after `breaks_stop` he stays and lies low
inline unsigned spots(Vec3 centre, float radius, const Place* places, unsigned count, unsigned n, float metre, Spot* out) {
    struct Candidate {
        Vec3 at;
        float weight;
        bool hidden, used;
    };
    std::array<Candidate, 192> all{};
    unsigned total = 0;
    for (unsigned i = 0; i < count && total < 128; ++i)
        if (watches(places[i].kind) && distance(places[i].at, centre) <= radius)
            all[total++] = {places[i].at, bonus, true, false};
    // Open spots: a sunflower spiral, even over the disc.
    for (unsigned i = 0; i < 48 && total < all.size(); ++i) {
        const float r = radius * std::sqrt((static_cast<float>(i) + .5f) / 48.f), a = 2.39996323f * static_cast<float>(i);
        all[total++] = {{centre.x + r * std::cos(a), centre.y + r * std::sin(a), centre.z}, 1.f, false, false};
    }
    unsigned made = 0;
    while (made < n) {
        Candidate* best = nullptr;
        float best_score = -1;
        for (unsigned i = 0; i < total; ++i) {
            Candidate& c = all[i];
            if (c.used) continue;
            float nearest = made ? std::numeric_limits<float>::infinity() : radius - distance(c.at, centre);
            for (unsigned k = 0; k < made; ++k) nearest = std::min(nearest, distance(c.at, out[k].at));
            if (made && nearest < apart * metre) continue;
            if (const float score = nearest * c.weight; score > best_score) best = &c, best_score = score;
        }
        if (!best) break; // no room left `apart` from the others
        best->used = true;
        out[made++] = {best->at, best->hidden};
    }
    return made;
}
} // namespace policy

// Set by the host module. The cover places within `radius` metres of `centre`, as the game offers them.
inline unsigned (*survey)(const s::World&, Address actor, s::Vec3 centre, float radius, policy::Place* out,
                          unsigned max) = nullptr;
// The game's order to the nearest free hiding place within `radius` metres of `spot` (attach it; the
// caller owns it), or 0. `found`: where it is.
inline Address (*hide_order)(const s::World&, Address actor, s::Vec3 spot, float radius, bool (*taken)(s::Vec3),
                             s::Vec3& found) = nullptr;
inline void (*stand_up)(Address actor) = nullptr;
inline void (*go_prone)(Address actor) = nullptr;
inline void (*crouch)(Address actor) = nullptr;
// The game's fire mode (0 open fire, 1 hold fire, 2 return fire), written as its own command does.
inline void (*set_fire_mode)(Address actor, unsigned mode) = nullptr;
// True for a man in a Fortify position: he is that module's.
inline bool (*fortified)(Address actor) = nullptr;
// The Recon button pressed for a man in a Fortify position: that ends for him, as for any order of
// the player's (the newer of the two buttons wins, either way round).
inline void (*leave_fortify)(Address actor) = nullptr;

namespace detail {
inline constexpr unsigned max_men = 32;
struct Scout {
    s::Identity man{};
    s::Vec3 spot{}, goal{};
    s::OrderRef order{};
    enum class State : Byte { pending, moving, hidden, travelling } state{};
    Tick since{}, alarmed{}, idle{}, looked{};
    unsigned group{};
    Byte fire_before{}, mode_before{}, mode_set{}, tries{};
    bool fire_set{};     // Return Fire given (once: after that the player's own choice stands)
    bool mode_touched{}; // his movement mode was changed by this module, last to `mode_set`
    bool hold_due{};     // Hold Position to be given once at his place
    bool danger{};       // an enemy near, as last looked
    bool routed{}, has_dest{}; // the destination of the player's order: looked for, found
    s::Vec3 dest{}, dest_before{}, came_from{};
    bool takeover{};     // his spot is round the player's destination: the player's own move order ends for him
    Tick cleared{}, pause{};
    bool hop{}, hop_hidden{}; // on his way to a waypoint; that waypoint is a hiding place
    bool at_hide{};      // sitting in a hiding place on the way
    bool crouched{};
    Tick spotted{};      // an enemy close by saw him then, from `spotter`
    s::Vec3 spotter{};
    bool broke{};        // he has fallen back in this alarm
    std::array<s::Vec3, 3> barred{}; // the ways his walk to a spot stopped short (as many as `respot`)
    Tick mode_differs{}; // since then his movement mode is not the one given him
    bool in_sight{};     // an enemy sees him now (for the log)
    bool busy_wait{};    // he hid where he was because something else held him: on to his spot when he is free
    Byte breaks{};       // fall-backs since he got his spot
    bool player_mode{};  // the player has changed his movement mode at his place: it stands
    bool ducked{}, duck{}; // stopped on his way for an enemy in this alarm; to look for a hiding place close by
    Byte respot{}, stalls{};
    float hop_left{};
    bool hidden_place{}; // the place he is at (or goes to) hides him
    bool spot_hidden{};  // his spot does
    bool low{};          // lying down by this module's doing
    bool off{};          // switched off: released at his next tick
    bool refuge{};       // away from his spot, behind something, until the enemy has gone
    bool sought{};       // he has looked for such a place in this alarm
};
inline std::array<Scout, 64> scouts{};
inline unsigned scout_count{}, next_group{1};
inline Address scene{};
inline Tick last_time{}, last_look{}, last_count{};
inline unsigned local_owner{}, seen_last{~0u};
struct Press {
    std::array<s::Identity, max_men> men{};
    unsigned n{};
};
inline std::array<Press, 4> presses{};
inline std::atomic<unsigned> press_count{};
inline std::mutex presses_mutex;
inline std::array<std::atomic<unsigned>, 64> lit{};
inline std::atomic<unsigned> pressed_for{};
inline std::atomic<bool> pressed_on{};
inline bool is_lit(unsigned id_plus_1) {
    for (const auto& one : lit)
        if (one.load(std::memory_order_relaxed) == id_plus_1) return true;
    return false;
}
inline void publish_lit() {
    for (unsigned i = 0; i < lit.size(); ++i)
        lit[i].store(i < scout_count && !scouts[i].off ? scouts[i].man.id + 1 : 0, std::memory_order_relaxed);
}
inline Scout* scout_of(Address actor) {
    for (unsigned i = 0; i < scout_count; ++i)
        if (scouts[i].man.matches(actor)) return &scouts[i];
    return nullptr;
}
inline void drop(Scout* p) {
    p->order.abandon();
    *p = scouts[--scout_count];
    scouts[scout_count] = {};
}
inline bool permit(const s::World&, Address actor, Address order) {
    const auto* p = scout_of(actor);
    return p && p->order.get() == order;
}
inline const Scout* claimant{};
inline float claim_radius{};
inline bool taken(s::Vec3 place) {
    for (unsigned i = 0; i < scout_count; ++i)
        if (&scouts[i] != claimant && policy::distance(scouts[i].goal, place) < claim_radius) return true;
    return false;
}
inline unsigned mode_of(Address actor) { return (read<unsigned>(read<Address>(actor, 0xdc8), 0x398) >> 12) & 3; }
inline unsigned fire_of(Address actor) { return (read<unsigned>(read<Address>(actor, 0xdc8), 0x398) >> 10) & 3; }
inline void set_mode(Address actor, int mode) {
    s::native<void (*)(Address, int)>(0x91B980)(read<Address>(actor, 0xdc8), mode);
}
// The nearest enemy this man knows the place of, within `radius`: one of his own sightings (sensor
// subjects: hostile, position known, not suppressed from the list).
inline bool enemy_near(Address actor, float radius) {
    const auto sensor = read<Address>(actor, 0xDD0);
    if (!sensor || read<Address>(sensor, 0x260) != actor) return false;
    const auto subs = s::span(sensor, 0x280);
    if (!subs.valid(8, 4096)) return false;
    const s::Vec3 here = s::pos(actor);
    for (auto p = subs.first; p != subs.end; p += 8) {
        const auto sub = read<Address>(p);
        if (!sub || read<Byte>(sub, 0x6C) || (read<unsigned>(sub, 0x14) & 0x1E) != 2 ||
            !(read<unsigned>(sub, 0x10) & (1u << 28)))
            continue;
        const s::Vec3 seen = read<s::Vec3>(sub, 0x28);
        if (std::isfinite(seen.x) && std::isfinite(seen.y) && policy::distance(here, seen) <= radius) return true;
    }
    return false;
}
// How many scouts an enemy sees at this moment: the enemies' own sightings (sensor subjects: hostile
// to them, visible now, of one of our men). For the log, and the measure of the whole thing.
inline unsigned seen_now(const s::World& w) {
    std::array<bool, 64> flagged{};
    std::array<float, 64> nearest{}, any{};
    std::array<bool, 64> aimed{};
    unsigned seen = 0;
    s::actors(w, [&](Address a) {
        if (s::owner(a) == local_owner || s::dead_human(a)) return;
        const auto sensor = read<Address>(a, 0xDD0);
        if (!sensor || read<Address>(sensor, 0x260) != a) return;
        const auto subs = s::span(sensor, 0x280);
        if (!subs.valid(8, 4096)) return;
        for (auto p = subs.first; p != subs.end; p += 8) {
            const auto sub = read<Address>(p);
            if (!sub || (read<unsigned>(sub, 0x14) & 0x1E) != 2 || !(read<unsigned>(sub, 0x10) & (1u << 29))) continue;
            const Address target = read<Address>(sub, 0x18);
            for (unsigned i = 0; i < scout_count; ++i)
                if (scouts[i].man.ptr == target) {
                    if (!flagged[i]) flagged[i] = true, ++seen;
                    // The nearest of the enemies that see him close by is the one he gets away from.
                    const s::Vec3 from = s::pos(a);
                    const auto brain = read<Byte>(a, 0x30) & 4 ? read<Address>(a, 0xdc8) : 0; // a soldier's
                    const bool engaging = brain && read<Address>(brain, 0x3b8) == sub;
                    const float off = policy::distance(from, s::pos(target));
                    if (any[i] == 0.f || off < any[i]) any[i] = off;
                    aimed[i] = aimed[i] || engaging;
                    if (off <= (engaging ? policy::engaged_within : policy::spotted_within) * w.length &&
                        (nearest[i] == 0.f || off < nearest[i]))
                        nearest[i] = off, scouts[i].spotted = w.now ? w.now : 1, scouts[i].spotter = from;
                }
        }
    });
    // Each new sighting, for the log: from how far, and how he was placed (the measure of hiding).
    for (unsigned i = 0; i < scout_count; ++i) {
        Scout& one = scouts[i];
        if (flagged[i] && !one.in_sight)
            log::write(log::Level::verbose, "RECON-SIGHTED man=%u from=%.0f m state=%u in_bush=%d prone=%d crouched=%d aimed=%d",
                       one.man.id, static_cast<double>(any[i] / w.length), static_cast<unsigned>(one.state),
                       static_cast<int>(one.hidden_place), static_cast<int>(one.low), static_cast<int>(one.crouched),
                       static_cast<int>(aimed[i]));
        one.in_sight = flagged[i];
    }
    return seen;
}
// Every hiding place of the scene (bushes: the cover search does not offer them), read once.
inline std::array<policy::Place, 4096> hides{};
inline unsigned hide_count{};
inline bool hides_loaded{};
inline Tick last_contact{};
// The edge of the playable ground, as far as the men have found it: a walk to a point beyond it ends
// on the edge, straight in line with the goal (seen in game: goal x 1531, stopped at x 1400, same y).
inline float edge_lo[2]{-1e9f, -1e9f}, edge_hi[2]{1e9f, 1e9f};
inline bool inside(s::Vec3 at) {
    return at.x >= edge_lo[0] && at.x <= edge_hi[0] && at.y >= edge_lo[1] && at.y <= edge_hi[1];
}
// A bound is taken only when a second walk has ended on the same line at another place along it (a
// fence or a wall stops a man too, but not two men 5 m apart on one coordinate), and never across
// the opposite bound.
struct EdgeSeen {
    float line{}, along{};
    bool any{};
};
inline EdgeSeen edge_seen[2][2]{};
inline bool learn_edge(s::Vec3 at, s::Vec3 goal, float L) {
    const float short_of[2]{goal.x - at.x, goal.y - at.y}, here[2]{at.x, at.y};
    for (int axis = 0; axis < 2; ++axis) {
        if (std::fabs(short_of[axis]) < 3.f * L || std::fabs(short_of[1 - axis]) > 2.f * L) continue;
        const bool most = short_of[axis] > 0;
        EdgeSeen& seen = edge_seen[axis][most];
        const bool again = seen.any && std::fabs(seen.line - here[axis]) < .5f * L &&
                           std::fabs(seen.along - here[1 - axis]) > 5.f * L;
        if (!again) {
            if (!seen.any || std::fabs(seen.line - here[axis]) >= .5f * L) seen = {here[axis], here[1 - axis], true};
            return false;
        }
        if (most ? here[axis] <= edge_lo[axis] + 20.f * L : here[axis] >= edge_hi[axis] - 20.f * L) return false;
        (most ? edge_hi : edge_lo)[axis] = here[axis];
        log::write(log::Level::verbose, "RECON-EDGE %c %s %.0f", axis ? 'y' : 'x', most ? "most" : "least",
                   static_cast<double>(here[axis]));
        return true;
    }
    return false;
}
inline void load_hides(const s::World& w, Address man) {
    if (hides_loaded || !survey || !s::live_runtime(w)) return;
    hides_loaded = true;
    hide_count = survey(w, man, {}, 1e6f, hides.data(), static_cast<unsigned>(hides.size()));
    log::write(log::Level::verbose, "RECON-HIDES %u in this scene", hide_count);
    // The terrain's own rectangle is the outermost edge there can be (5 m inside it: no spot on the rim).
    // A mission's playable ground is often smaller: that edge is learnt as before (learn_edge).
    if (const Address terrain = read<Address>(w.scene, 0x18)) {
        const Address levels = read<Address>(terrain, 0x58);
        const Address level = levels && levels != read<Address>(terrain, 0x60) ? read<Address>(levels) : 0;
        const int cell = level ? read<int>(level) : 0;
        const float off[2]{read<float>(terrain, 0x34), read<float>(terrain, 0x38)};
        for (int axis = 0; axis < 2 && cell > 0; ++axis) {
            const int cells = read<int>(level, axis ? 0x1C : 0x18);
            if (cells <= 0 || !std::isfinite(off[axis])) continue;
            const float in = 5.f * w.length;
            edge_lo[axis] = -off[axis] + in;
            edge_hi[axis] = static_cast<float>(cells) * static_cast<float>(cell) - off[axis] - in;
        }
        log::write(log::Level::verbose, "RECON-TERRAIN x %.0f..%.0f y %.0f..%.0f", static_cast<double>(edge_lo[0]),
                   static_cast<double>(edge_hi[0]), static_cast<double>(edge_lo[1]), static_cast<double>(edge_hi[1]));
    }
}
// The hiding place that takes a man at `at` farthest towards `spot` in one bound; false: none, and
// `out` is a point in the open on the straight line.
inline bool waypoint(const Scout* p, s::Vec3 at, s::Vec3 spot, float L, s::Vec3& out) {
    const float left = policy::distance(at, spot);
    float best = policy::hop_gain * L;
    bool found = false;
    claimant = p;
    claim_radius = 3.f * L;
    for (unsigned i = 0; i < hide_count; ++i) {
        const s::Vec3 h{hides[i].at.x, hides[i].at.y, at.z};
        const float away = policy::distance(at, h);
        if (away < policy::hop_least * L || away > policy::hop_most * L || !inside(h)) continue;
        const float gain = left - policy::distance(h, spot);
        if (gain > best && !taken(h)) best = gain, out = h, found = true;
    }
    if (!found && left > 1.f) {
        const float t = std::min(1.f, policy::hop_open * L / left);
        out = {at.x + (spot.x - at.x) * t, at.y + (spot.y - at.y) * t, at.z};
    }
    return found;
}
// The nearest free hiding place within `radius` of `at`.
// Is `place` nearer than `within` to the spot of another scout?
inline bool crowds(const Scout* p, s::Vec3 place, float within) {
    for (unsigned i = 0; i < scout_count; ++i)
        if (&scouts[i] != p && !scouts[i].off &&
            policy::distance({scouts[i].spot.x, scouts[i].spot.y, place.z}, place) < within)
            return true;
    return false;
}
// `clear`: not within that distance of another scout's spot (a new spot of his own keeps the spacing).
// `barred`: the ways he could not go from here (unit vectors); a place within 60 degrees of one is left out.
inline bool nearest_hide(const Scout* p, s::Vec3 at, float radius, float L, s::Vec3& out, float clear = 0,
                         const s::Vec3* barred = nullptr, unsigned bars = 0) {
    float best = radius;
    bool found = false;
    claimant = p;
    claim_radius = 3.f * L;
    for (unsigned i = 0; i < hide_count; ++i) {
        const s::Vec3 h{hides[i].at.x, hides[i].at.y, at.z};
        const float away = policy::distance(at, h);
        if (!(away < best) || !inside(h) || taken(h) || (clear > 0 && crowds(p, h, clear))) continue;
        bool shut = false;
        for (unsigned b = 0; b < bars && !shut; ++b)
            shut = (h.x - at.x) * barred[b].x + (h.y - at.y) * barred[b].y > .5f * away;
        if (!shut) best = away, out = h, found = true;
    }
    return found;
}
// The nearest free hiding place within `back_most` that is clearly farther from `enemy` than `at` is.
inline bool away_hide(const Scout* p, s::Vec3 at, s::Vec3 enemy, float L, s::Vec3& out) {
    const float now_off = policy::distance(at, {enemy.x, enemy.y, at.z});
    float best = policy::back_most * L;
    bool found = false;
    claimant = p;
    claim_radius = 3.f * L;
    for (unsigned i = 0; i < hide_count; ++i) {
        const s::Vec3 h{hides[i].at.x, hides[i].at.y, at.z};
        const float away = policy::distance(at, h);
        if (away < best && policy::distance(h, {enemy.x, enemy.y, at.z}) >= now_off + policy::back_gain * L && inside(h) &&
            !taken(h))
            best = away, out = h, found = true;
    }
    return found;
}
// The men of one group get their spots: the area round their middle (or round `round`, the point the
// player sent them to), the nearest man to each spot.
inline void assign(const s::World& w, const Address* men, unsigned n, unsigned group, const s::Vec3* round = nullptr) {
    if (!n) return;
    const float metre = w.length;
    load_hides(w, men[0]);
    s::Vec3 centre{};
    for (unsigned i = 0; i < n; ++i) {
        const auto at = s::pos(men[i]);
        centre = {centre.x + at.x / static_cast<float>(n), centre.y + at.y / static_cast<float>(n),
                  centre.z + at.z / static_cast<float>(n)};
    }
    if (round) centre = *round;
    const float radius = policy::radius_for(n) * metre;
    static std::array<policy::Place, 128> places; // game thread only
    unsigned fitting = 0, found = 0;
    // Not a place a scout outside this lot has (the men the player did not send keep theirs).
    std::array<const Scout*, max_men> mine{};
    for (unsigned k = 0; k < n; ++k) mine[k] = scout_of(men[k]);
    const auto usable = [&](unsigned i) {
        const s::Vec3 h{hides[i].at.x, hides[i].at.y, centre.z};
        if (!detail::inside(h) || policy::distance(h, centre) > radius) return false;
        for (unsigned k = 0; k < scout_count; ++k)
            if (!scouts[k].off && std::find(mine.begin(), mine.begin() + n, &scouts[k]) == mine.begin() + n &&
                policy::distance({scouts[k].spot.x, scouts[k].spot.y, centre.z}, h) < policy::apart * metre)
                return false;
        return true;
    };
    for (unsigned i = 0; i < hide_count; ++i) fitting += usable(i);
    const unsigned stride = fitting / static_cast<unsigned>(places.size()) + 1;
    for (unsigned i = 0, k = 0; i < hide_count && found < places.size(); ++i)
        if (usable(i) && k++ % stride == 0)
            places[found++] = {{hides[i].at.x, hides[i].at.y, centre.z}, hides[i].kind};
    std::array<policy::Spot, max_men> planned{};
    const unsigned made = policy::spots(centre, radius, places.data(), found, n, metre, planned.data());
    for (unsigned i = 0; i < made; ++i) { // an open spot beyond the edge: on the edge, a little inside
        const float in = 2.f * metre;
        planned[i].at.x = std::clamp(planned[i].at.x, edge_lo[0] + in, edge_hi[0] - in);
        planned[i].at.y = std::clamp(planned[i].at.y, edge_lo[1] + in, edge_hi[1] - in);
    }
    std::array<bool, max_men> placed{};
    unsigned hidden = 0;
    for (unsigned i = 0; i < made; ++i) {
        unsigned best = n;
        float best_d = 0;
        for (unsigned k = 0; k < n; ++k) {
            if (placed[k]) continue;
            const float d = policy::distance(s::pos(men[k]), planned[i].at);
            if (best == n || d < best_d) best = k, best_d = d;
        }
        if (best == n) break;
        placed[best] = true;
        Scout* p = scout_of(men[best]);
        if (!p) {
            if (scout_count == scouts.size()) continue;
            p = &scouts[scout_count++];
            *p = {};
            p->man = s::identity(men[best]);
            p->fire_before = static_cast<Byte>(s::live_runtime(w) ? fire_of(men[best]) : 0);
            p->mode_before = static_cast<Byte>(s::live_runtime(w) ? mode_of(men[best]) : 0);
            ++stat_scouts;
        }
        p->order.abandon();
        p->refuge = p->sought = false;
        p->routed = p->has_dest = p->hop = p->at_hide = false;
        p->respot = 0;
        p->takeover = round != nullptr;
        p->pause = p->cleared = 0;
        p->idle = 0;
        p->spot = p->goal = planned[i].at;
        p->breaks = 0;
        p->busy_wait = false;
        p->broke = false;
        p->spotted = 0;
        p->hidden_place = p->spot_hidden = planned[i].hidden;
        p->stalls = 0;
        p->state = Scout::State::pending;
        p->since = w.now;
        p->group = group;
        p->tries = 0;
        p->off = false;
        hidden += planned[i].hidden;
    }
    for (unsigned k = 0; k < n; ++k)
        if (Scout* left = placed[k] ? nullptr : scout_of(men[k])) left->has_dest = false;
    log::write(log::Level::verbose,
               "RECON-ASSIGN men=%u group=%u centre=(%.0f %.0f) radius=%.0f places=%u spots=%u hidden=%u open=%u",
               n, group, static_cast<double>(centre.x), static_cast<double>(centre.y), static_cast<double>(radius), found,
               made, hidden, made - hidden);
}
// The button was pressed for these men. More than half of them scouting: it ends. Otherwise they all begin.
inline void toggle(const s::World& w, const Press& press) {
    const unsigned local = s::live_runtime(w) ? read<Byte>(w.base, runtime::table().glob.local_player) : 0u;
    std::array<Address, max_men> men{};
    unsigned n = 0, scouting = 0;
    const auto add = [&](Address a) {
        men[n++] = a;
        const auto* p = scout_of(a);
        scouting += p && !p->off;
    };
    for (unsigned i = 0; i < press.n; ++i)
        if (const Address a = s::resolve(w, press.men[i]);
            a && s::user_human(a) && (!s::live_runtime(w) || s::owner(a) == local))
            add(a);
    // One man handed over for a selection of several: he stands for his group (see defend_position).
    if (n == 1 && s::live_runtime(w))
        if (const Address group = read<Address>(read<Address>(men[0], 0xdc8), 0x100);
            group && read<Address>(group, 0xa8) == men[0]) {
            const Address first = men[0];
            s::actors(w, [&](Address a) {
                const Address brain = a != first ? s::user_human(a) : 0;
                if (brain && read<Address>(brain, 0x100) == group && s::owner(a) == local && n < men.size()) add(a);
            });
        }
    if (!n) return;
    local_owner = local;
    if (scouting * 2 > n) {
        for (unsigned i = 0; i < n; ++i)
            if (auto* p = scout_of(men[i])) p->off = true;
        log::write(log::Level::verbose, "RECON-END men=%u", n);
        return;
    }
    if (leave_fortify)
        for (unsigned i = 0; i < n; ++i) leave_fortify(men[i]);
    assign(w, men.data(), n, next_group++);
}
// Twice a second: a group whose men have all stopped after a move of the player's spreads out again
// where it stands.
inline void regroup(const s::World& w) {
    if (last_look && w.now - last_look < w.duration(.5f)) return;
    last_look = w.now;
    publish_lit();
    for (unsigned i = scout_count; i-- > 0;) {
        const auto man = s::resolve(w, scouts[i].man);
        if (!man || s::dead_human(man)) drop(&scouts[i]);
    }
    if (s::live_runtime(w) && scout_count && w.now - last_count > w.duration(1.f)) {
        last_count = w.now;
        if (const unsigned seen = seen_now(w); seen != seen_last) {
            seen_last = seen;
            log::write(log::Level::verbose, "RECON-SEEN scouts=%u seen_by_enemy=%u", scout_count, seen);
        }
    }
    // The men the player sent somewhere: their spots are chosen round that point at once, and each
    // goes to his own (no walk there in a bunch first).
    for (unsigned i = 0; i < scout_count; ++i) {
        if (scouts[i].state != Scout::State::travelling || scouts[i].off || !scouts[i].has_dest) continue;
        const unsigned group = scouts[i].group;
        const s::Vec3 to = scouts[i].dest;
        std::array<Address, max_men> men{};
        unsigned n = 0;
        for (unsigned k = 0; k < scout_count && n < men.size(); ++k) {
            const Scout& other = scouts[k];
            if (other.group != group || other.off || other.state != Scout::State::travelling || !other.has_dest ||
                std::fabs(other.dest.x - to.x) > 1.f || std::fabs(other.dest.y - to.y) > 1.f)
                continue;
            if (const Address a = s::resolve(w, other.man)) men[n++] = a;
        }
        if (!n) continue;
        log::write(log::Level::verbose, "RECON-ROUTE group=%u men=%u to=(%.0f %.0f)", group, n, static_cast<double>(to.x),
                   static_cast<double>(to.y));
        assign(w, men.data(), n, group, &to);
    }
    // Only the men the player sent somewhere get new spots, round where they stopped: the others
    // keep theirs. A man who has not stopped two minutes after the order (boarded, on an errand, an
    // attack order) is not waited for.
    for (unsigned i = 0; i < scout_count; ++i) {
        const unsigned group = scouts[i].group;
        if (scouts[i].state != Scout::State::travelling || scouts[i].off) continue;
        std::array<Address, max_men> men{};
        unsigned n = 0;
        bool arrived = true;
        for (unsigned k = 0; k < scout_count && n < men.size(); ++k) {
            const Scout& other = scouts[k];
            if (other.group != group || other.off || other.state != Scout::State::travelling) continue;
            if (!(other.idle && w.now - other.idle > w.duration(1.5f))) {
                if (other.since && w.now - other.since > w.duration(120.f)) continue;
                arrived = false; // still on his way
                break;
            }
            if (const Address a = s::resolve(w, other.man)) men[n++] = a;
        }
        if (arrived && n) {
            log::write(log::Level::verbose, "RECON-ARRIVED group=%u men=%u", group, n);
            assign(w, men.data(), n, group);
        }
    }
}
} // namespace detail

inline void reset() {
    for (unsigned i = 0; i < detail::scout_count; ++i) detail::scouts[i].order.abandon();
    detail::scouts = {};
    detail::scout_count = 0;
    detail::next_group = 1;
    detail::last_look = detail::last_count = 0;
    detail::seen_last = ~0u;
    detail::hides_loaded = false;
    detail::hide_count = 0;
    detail::last_contact = 0;
    detail::edge_lo[0] = detail::edge_lo[1] = -1e9f;
    detail::edge_hi[0] = detail::edge_hi[1] = 1e9f;
    for (auto& axis : detail::edge_seen)
        for (auto& side : axis) side = {};
    {
        std::lock_guard<std::mutex> lock(detail::presses_mutex);
        detail::press_count = 0;
    }
    for (auto& id : detail::lit) id = 0;
    detail::pressed_for = 0;
    stat_presses = 0;
}
// For the button's look (interface thread). -1: not our button. 1: he is scouting. 0: he is not.
inline int button_lit(Address action, Address selected) {
    if (!action || s::native_string(action + 0x440) != action_name) return -1;
    if (!selected) return 0;
    const unsigned id = read<unsigned>(selected, 0xC0) + 1;
    if (!id) return 0;
    if (detail::pressed_for.load() == id) return detail::pressed_on.load();
    return detail::is_lit(id);
}
// The game's handler for a press of a plain action button. True when the action is ours.
inline bool pressed(Address action, Address selection) {
    namespace d = detail;
    if (!action || !selection || s::native_string(action + 0x440) != action_name) return false;
    const auto list = s::span(selection, 0);
    d::Press press{};
    if (list.valid(sizeof(Address), 4096))
        for (Address at = list.first; at != list.end && press.n < press.men.size(); at += sizeof(Address))
            if (const Address a = read<Address>(at); a && s::live_entity(a)) press.men[press.n++] = s::identity(a);
    if (press.n) {
        std::lock_guard<std::mutex> lock(d::presses_mutex);
        if (const unsigned k = d::press_count; k < d::presses.size()) {
            const unsigned id = press.men[0].id + 1;
            d::pressed_on = !d::is_lit(id);
            d::pressed_for = id;
            d::presses[k] = press, d::press_count = k + 1;
        }
    }
    ++stat_presses;
    return true;
}
// A command of the player's reached the man: he follows it, still a scout, and hides again where he stops.
inline void on_command(Address actor) {
    if (auto* p = detail::scout_of(actor); p && !p->off) {
        p->order.abandon();
        p->refuge = false;
        p->state = detail::Scout::State::travelling;
        p->routed = p->has_dest = p->takeover = p->hop = p->duck = p->at_hide = p->hold_due = false;
        p->pause = 0;
        p->idle = 0;
        // The group's move destination as it is before this command is carried out.
        p->dest_before = {};
        if (const Address group = read<Address>(read<Address>(actor, 0xdc8), 0x100); runtime::is_plausible_ptr(group))
            p->dest_before = {read<float>(group, 0x144), read<float>(group, 0x148), 0};
        p->since = 0; // set at his next tick
    }
}
// For the game's idle regroup: a scout at his place is not walked back to his squad leader.
inline bool keeps_place(Address actor) {
    const auto* p = detail::scout_of(actor);
    return p && !p->off && p->state != detail::Scout::State::travelling;
}
// A new scene or a reload forgets everything; then the presses are answered. Game thread.
inline void take_presses(const s::World& w) {
    namespace d = detail;
    const auto current = s::entity_scene(w);
    if (current != d::scene || w.now < d::last_time) {
        reset();
        d::scene = current;
    }
    d::last_time = w.now;
    if (!current) return;
    d::regroup(w);
    if (!d::press_count.load(std::memory_order_relaxed)) return;
    std::array<d::Press, 4> taken;
    unsigned count = 0;
    {
        std::lock_guard<std::mutex> lock(d::presses_mutex);
        count = d::press_count;
        for (unsigned i = 0; i < count; ++i) taken[i] = d::presses[i];
        d::press_count = 0;
    }
    for (unsigned i = 0; i < count; ++i) {
        if (runtime::is_host_emit(s::base)) { // single-player only
            log::write(log::Level::summary, "Recon area: ignored, it works in single-player only");
            continue;
        }
        d::toggle(w, taken[i]);
    }
    d::publish_lit();
    {
        std::lock_guard<std::mutex> lock(d::presses_mutex);
        if (!d::press_count) d::pressed_for = 0;
    }
}
// Call from the serial actor callback, for every actor.
inline void tick(const s::World& w, Address actor) {
    namespace d = detail;
    using State = d::Scout::State;
    take_presses(w);
    d::Scout* p = d::scout_of(actor);
    if (!p) return;
    const float L = w.length;
    const bool live = s::live_runtime(w);
    const auto ours = [&] { return !live || s::autonomous(actor, false); };
    const s::Vec3 at = s::pos(actor);
    const auto note = [&](const char* what) {
        log::write(log::Level::verbose, "RECON-SCOUT man=%u %s at=(%.0f %.0f) spot=(%.0f %.0f) state=%u fire=%u mode=%u free=%d",
                   p->man.id, what, static_cast<double>(at.x), static_cast<double>(at.y), static_cast<double>(p->spot.x),
                   static_cast<double>(p->spot.y), static_cast<unsigned>(p->state), live ? d::fire_of(actor) : 0u,
                   live ? d::mode_of(actor) : 0u, live ? static_cast<int>(s::free_slot(actor)) : 1);
    };
    // The end: his fire mode and movement mode as they were, on his feet.
    const auto release = [&](const char* what) {
        note(what);
        if (live) {
            if (set_fire_mode && d::fire_of(actor) == 2) set_fire_mode(actor, p->fire_before);
            if (ours()) {
                if ((p->low || p->crouched) && stand_up) stand_up(actor);
                // His movement mode as it was, unless the player has changed it since.
                if (p->mode_touched && !p->player_mode && d::mode_of(actor) == p->mode_set &&
                    p->mode_set != p->mode_before)
                    d::set_mode(actor, p->mode_before);
            }
        }
        d::drop(p);
    };
    if (p->off) return release("released: switched off");
    if (const Address chassis = live ? read<Address>(actor, 0xde0) : 0; chassis && read<int>(chassis, 0x18))
        return release("released: under direct control");
    if (fortified && fortified(actor)) return release("released: in a Fortify position");
    // Return fire, given once: a mode the player sets afterwards stands, and is then not put back.
    if (live && set_fire_mode && !p->fire_set) {
        p->fire_set = true;
        if (d::fire_of(actor) != 2) set_fire_mode(actor, 2);
    }
    const auto own_mode = [&](int mode) {
        if (static_cast<int>(d::mode_of(actor)) == mode) return;
        d::set_mode(actor, mode);
        p->mode_touched = true;
        p->mode_set = static_cast<Byte>(mode);
    };
    // An enemy near (looked for twice a second): to ground, and up again when it has been calm for a while.
    if (live && (!p->looked || w.now - p->looked > w.duration(.5f))) {
        p->looked = w.now ? w.now : 1;
        p->danger = d::enemy_near(actor, policy::alarm * L);
        if (p->danger || d::enemy_near(actor, policy::aware * L)) d::last_contact = w.now ? w.now : 1;
    }
    // Seen by an enemy close by is an alarm too, also when he has not seen that enemy himself.
    const bool spotted = live && p->spotted && w.now - p->spotted < w.duration(policy::spotted_seconds);
    if (p->danger || spotted) {
        if (!p->alarmed) ++stat_alarms;
        p->alarmed = w.now ? w.now : 1;
    } else if (p->alarmed &&
               w.now - p->alarmed > w.duration(p->broke ? policy::away_seconds : policy::calm_seconds)) {
        p->alarmed = 0;
        p->sought = p->ducked = p->broke = false;
    }
    // He stays where he is now: low (crouching in a hiding place, lying anywhere else), and no longer
    // following his leader; Hold Position follows once, as soon as his order slot is free.
    const auto settle = [&](bool at_spot, const char* what, bool here_hides = false) {
        p->order.abandon();
        p->goal = at;
        p->state = State::hidden;
        p->since = w.now;
        p->hold_due = true;
        p->hidden_place = at_spot ? p->spot_hidden : here_hides;
        p->takeover = false;
        if (live && ours()) {
            if (!p->hidden_place || p->alarmed || policy::bush_prone) {
                if (go_prone && !p->low) go_prone(actor);
                p->low = true;
            } else if (crouch) {
                crouch(actor);
                p->crouched = true;
            }
            s::native<void (*)(Address, Byte)>(0x91B360)(read<Address>(actor, 0xdc8), 0);
        }
        note(what);
    };
    const auto lie_down = [&] {
        if (p->low || !go_prone || !live || !ours()) return;
        p->low = true;
        p->crouched = false;
        go_prone(actor);
        note("enemy near: down");
    };
    switch (p->state) {
    case State::travelling: {
        if (!p->since) p->since = w.now ? w.now : 1, p->came_from = at;
        // Where the player sent him: the destination of the group's move (group+0x144: x, y; seen in
        // game to be the point the squad arrives at). Read a moment after the command.
        if (live && !p->routed && w.now - p->since > w.duration(.3f)) {
            p->routed = true;
            if (const Address group = read<Address>(read<Address>(actor, 0xdc8), 0x100); runtime::is_plausible_ptr(group)) {
                const s::Vec3 to{read<float>(group, 0x144), read<float>(group, 0x148), at.z};
                if (std::isfinite(to.x) && std::isfinite(to.y) && (std::fabs(to.x) > .01f || std::fabs(to.y) > .01f) &&
                    (to.x != p->dest_before.x || to.y != p->dest_before.y) && policy::distance(to, at) > 10.f * L)
                    p->dest = to, p->has_dest = true;
            }
        }
        // The player's order: walked as the game walks it; down while an enemy is near.
        if (p->alarmed) {
            lie_down();
        } else if ((p->low || p->crouched) && stand_up && live && ours()) {
            p->low = p->crouched = false;
            stand_up(actor);
            note("the player's order: up");
        } else if (p->low && stand_up && live && ours()) {
            p->low = false;
            stand_up(actor);
            note("calm again: up");
        }
        const bool idle = !live || (s::free_slot(actor) && ours());
        if (!idle) p->idle = 0;
        else if (!p->idle) p->idle = w.now ? w.now : 1;
        // A command that moved him nowhere (a stance, a fire mode): he is where he was.
        if (p->idle && w.now - p->idle > w.duration(1.f) && p->routed && !p->has_dest &&
            policy::distance(at, p->came_from) < 3.f * L) {
            settle(policy::distance(at, p->spot) <= 3.f * L, "a command without a move: stays");
            p->hold_due = false;
        }
        break; // `regroup` gives the group its new spots when all have stopped
    }
    case State::pending: {
        if (!(s::free_slot(actor) && ours())) {
            // His spot is round the point the player sent the squad to: the walk there in a bunch ends
            // for him (the game's own way of putting an order in place of another, here: none).
            if (p->takeover && live && w.now - p->since < w.duration(6.f) &&
                (!p->cleared || w.now - p->cleared > w.duration(1.f))) {
                p->cleared = w.now ? w.now : 1;
                if (const Address brain = read<Address>(actor, 0xdc8); !(read<unsigned>(brain, 0x39C) & 0x01000000u)) {
                    s::native<void (*)(Address, Address)>(0x91DB30)(brain, 0);
                    s::native<void (*)(Address, Byte)>(0x91B360)(brain, 0); // and he no longer follows his leader
                    note("the squad's walk ends for him");
                }
            }
            // Held by something else: he hides where he is.
            if (w.now - p->since > w.duration(20.f)) {
                p->refuge = p->alarmed != 0; // stopped for an enemy: on to his spot when it is calm
                settle(false, "busy: hides where he is");
                p->busy_wait = true;
            }
            break;
        }
        p->takeover = false;
        if (p->pause && w.now < p->pause) break; // sitting at a waypoint
        if (p->alarmed) { // an enemy near: he does not get up; after a while this is his place for now
            // Caught on his way: a hiding place a few steps off first, unless the enemy is too near to get up.
            if (p->duck) {
                p->duck = false;
                if (s::Vec3 h{}; live && !d::enemy_near(actor, policy::too_near * L) &&
                                 d::nearest_hide(p, at, policy::duck_within * L, L, h) && s::move(actor, h, d::permit, p->order)) {
                    p->goal = h;
                    p->hop = p->hop_hidden = true;
                    p->state = State::moving;
                    p->since = w.now;
                    note("enemy near: to a hiding place close by");
                    break;
                }
            }
            lie_down();
            if (w.now - p->since > w.duration(policy::wait_most)) {
                p->refuge = true; // on to his spot when it is calm
                settle(false, "enemy near: stays hidden here", p->at_hide);
            }
            break;
        }
        if (live && !p->player_mode) own_mode(0); // Hold Position would walk him back
        const bool contact = d::last_contact && w.now - d::last_contact < w.duration(policy::contact_seconds);
        s::Vec3 goal = p->spot;
        bool hop = false, hop_hidden = false;
        if (contact && p->stalls < 2 && policy::distance(at, p->spot) > policy::hop_from * L) {
            p->hop_left = policy::distance(at, p->spot);
            hop = true;
            hop_hidden = d::waypoint(p, at, p->spot, L, goal);
        }
        p->goal = goal;
        if (!s::move(actor, goal, d::permit, p->order)) {
            p->goal = at;
            if (++p->tries > 3) settle(false, "no way there: hides where he is");
            break;
        }
        p->hop = hop;
        p->hop_hidden = hop_hidden;
        p->at_hide = false;
        // An enemy he knows of within `sneak_within`: he crawls this stretch (spotted from half as far as
        // a man on his feet; about 1 m/s). Not a long walk in one piece: that would take minutes.
        const bool sneak = live && go_prone && (hop || policy::distance(at, goal) <= policy::hop_from * L) &&
                           d::enemy_near(actor, policy::sneak_within * L);
        if (sneak) {
            if (!p->low) go_prone(actor);
            p->low = true;
            p->crouched = false;
        } else if ((p->low || p->crouched) && stand_up && live) {
            p->low = p->crouched = false;
            stand_up(actor);
        }
        p->state = State::moving;
        p->since = w.now;
        ++stat_hides;
        note(sneak ? (hop ? "crawling a bound" : "crawling to his spot")
                   : !hop ? "to his spot" : hop_hidden ? "a bound to a hiding place" : "a bound across the open");
        break;
    }
    case State::moving: {
        // An enemy near while he walks to a far spot: he stops (his own order ends) and hides.
        if (p->alarmed && !p->ducked && !p->refuge && live && policy::distance(at, p->goal) > policy::duck_within * L) {
            p->ducked = true;
            if (const Address brain = read<Address>(actor, 0xdc8);
                !(read<unsigned>(brain, 0x39C) & 0x01000000u) && s::current_order(actor, p->order.get())) {
                p->order.abandon();
                s::native<void (*)(Address, Address)>(0x91DB30)(brain, 0);
                p->hop = false;
                p->duck = true;
                p->state = State::pending;
                p->since = w.now;
                note("enemy near: stops on his way");
                break;
            }
        }
        if (p->alarmed && !(p->refuge && p->hop_hidden)) lie_down(); // falling back, he runs
        // At his place: his walk has ended near it, or he is on it. (Not at 2.5 m while he still walks:
        // seen in game, that left him standing in front of his bush instead of in it.)
        const bool stopped = !live || (s::free_slot(actor) && ours());
        const float off = policy::distance(at, p->goal);
        const bool there = off <= .8f * L || (stopped && off <= 2.5f * L);
        if (!there && !stopped && w.now - p->since < w.duration(90.f)) break;
        if (!there && stopped && w.now - p->since < w.duration(1.5f)) break; // the order has not begun
        if (!there && !stopped && live) { // still walking after a minute and a half: the walk ends here
            if (const Address brain = read<Address>(actor, 0xdc8);
                !(read<unsigned>(brain, 0x39C) & 0x01000000u) && s::current_order(actor, p->order.get())) {
                p->order.abandon();
                s::native<void (*)(Address, Address)>(0x91DB30)(brain, 0);
            }
            p->tries = 2;
        }
        if (!there && stopped && d::learn_edge(at, p->goal, L)) p->tries = 2; // the edge of the map: no use trying again
        if (!there && p->tries < 2 && !p->alarmed && !p->refuge) { // cut short: once more
            ++p->tries;
            p->state = State::pending;
            p->since = w.now;
            note("stopped short, sent again");
            break;
        }
        if (p->hop) { // a waypoint reached, or as near as he got: a short sit, then on
            p->order.abandon();
            p->stalls = policy::distance(at, p->spot) > p->hop_left - 3.f * L ? static_cast<Byte>(p->stalls + 1) : Byte{};
            p->hop = false;
            p->tries = 0;
            p->state = State::pending;
            p->since = w.now;
            p->pause = w.now + w.duration(2.f + static_cast<float>(p->man.id % 3));
            p->at_hide = there && p->hop_hidden;
            if (live && ours()) {
                if (p->at_hide && !p->alarmed && crouch) {
                    crouch(actor), p->crouched = true;
                } else if (go_prone && !p->low) {
                    go_prone(actor), p->low = true;
                }
            }
            note(p->at_hide ? "in a hiding place on the way" : "down on the way");
            break;
        }
        // His spot cannot be reached (the edge of the map, water): the nearest hiding place instead, once.
        // Not one that lies the way he could not go (a bush beyond the edge is no nearer than the spot was).
        if (!there && !p->refuge && p->respot < p->barred.size()) {
            const float short_by = policy::distance(at, p->goal);
            p->barred[p->respot] = short_by > 0.f ? s::Vec3{(p->goal.x - at.x) / short_by, (p->goal.y - at.y) / short_by, 0.f}
                                                  : s::Vec3{};
            ++p->respot;
            if (s::Vec3 other{};
                d::nearest_hide(p, at, policy::respot_within * L, L, other, policy::apart * L, p->barred.data(), p->respot) ||
                d::nearest_hide(p, at, policy::respot_within * L, L, other, 0, p->barred.data(), p->respot)) {
                p->order.abandon();
                p->spot = other;
                p->hidden_place = p->spot_hidden = true;
                p->tries = 0;
                p->state = State::pending;
                p->since = w.now;
                note("stopped short: to the nearest hiding place");
                break;
            }
        }
        settle(there && !p->refuge, there ? "in his place, hidden" : "hidden where he stopped",
               there && p->refuge && p->hop_hidden);
        break;
    }
    case State::hidden:
        // The game's Hold Position mode keeps the squad's own logic from walking him off.
        if (p->hold_due && live && ours() && s::free_slot(actor)) {
            p->hold_due = false;
            if (d::mode_of(actor) == 0 && !p->player_mode) own_mode(1);
            note("holds his place");
            if (!p->hidden_place && !p->low && go_prone) p->low = true, go_prone(actor);
        } else if (!p->hold_due && live && !p->player_mode && p->mode_touched && d::mode_of(actor) != p->mode_set) {
            // Another mode than the one given him, and for some seconds (the game itself changes it for a
            // moment when the squad is ordered about): the player's choice from here on.
            if (!p->mode_differs) {
                p->mode_differs = w.now ? w.now : 1;
            } else if (w.now - p->mode_differs > w.duration(3.f)) {
                p->player_mode = true;
                note("his movement mode was changed: it stands");
            }
        } else {
            p->mode_differs = 0;
        }
        // Seen by an enemy close by: he breaks contact, one bound back to a hiding place farther from
        // that enemy, and comes back when it is calm.
        if (spotted && !p->broke && p->breaks < policy::breaks_stop && d::fire_of(actor) != 0 && s::free_slot(actor) &&
            ours()) {
            p->broke = true;
            if (s::Vec3 back{}; d::away_hide(p, at, p->spotter, L, back)) {
                if (!p->player_mode) own_mode(0);
                if (!s::move(actor, back, d::permit, p->order)) {
                    p->hold_due = true; // no order given: Hold Position again
                } else {
                    // Seen here again and again: the bush he falls back to is his place from now on.
                    // Not one within `apart` of another scout's place: there he only waits.
                    if (++p->breaks >= policy::breaks_most && !d::crowds(p, back, policy::apart * L))
                        p->spot = back, p->spot_hidden = true;
                    if ((p->low || p->crouched) && stand_up) p->low = p->crouched = false, stand_up(actor);
                    p->goal = back;
                    p->refuge = true;
                    p->hop = false;
                    p->hop_hidden = true;
                    p->state = State::moving;
                    p->since = w.now;
                    ++stat_alarms;
                    note("seen by an enemy: falls back");
                    break;
                }
            }
        }
        // Held by something else when he was to go (a work he was at, a house he sat in): on to his spot
        // once he is free, if it is calm.
        if (p->busy_wait && !p->alarmed && live && ours() && s::free_slot(actor) && w.now - p->since > w.duration(3.f)) {
            p->busy_wait = p->refuge = p->sought = false;
            p->tries = 0;
            p->state = State::pending;
            p->since = w.now;
            note("free again: to his spot");
            break;
        }
        if (p->alarmed) {
            // In the open: behind something close by, unless the enemy is too near to get up.
            if (!p->hidden_place && !p->refuge && !p->sought && hide_order && live && s::free_slot(actor) && ours() &&
                !d::enemy_near(actor, policy::too_near * L)) {
                p->sought = true;
                s::Vec3 found{};
                d::claimant = p;
                d::claim_radius = 1.2f * L;
                if (const Address job = hide_order(w, actor, at, policy::refuge_within, d::taken, found)) {
                    if (!p->player_mode) own_mode(0);
                    s::attach(actor, job);
                    p->goal = found;
                    p->refuge = true;
                    p->hop_hidden = false;
                    p->state = State::moving;
                    p->since = w.now;
                    note("enemy near: behind something");
                    break;
                }
            }
            lie_down();
        } else if (p->refuge) {
            p->refuge = p->sought = false;
            p->tries = 0;
            p->state = State::pending;
            p->since = w.now;
            note("calm again: back to his spot");
        } else if (p->low && p->hidden_place && !policy::bush_prone && crouch && live && ours() &&
                   w.now - p->since > w.duration(2.f)) {
            p->low = false;
            p->crouched = true;
            crouch(actor);
            note("calm again: up to a crouch");
        }
        break;
    }
}
} // namespace goh::recon_area
