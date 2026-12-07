#pragma once

#include "ai_support_26734796.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cmath>

// Defend position: the selected men hold a point. The companion file mod (filemod/) lets the player
// place one marker entity, "defend_zone", with a click or a drag. This module finds new markers, reads
// spot, the direction of the placing drag and the men who placed it. The marker is the centre of an
// area sized by headcount (the ring shown, or wider for many men). A drag points at the
// expected enemy; a click faces the enemy the men are engaging or, with none known, defends all round.
// The men get staggered spots filling the area, by role (machine gun on the axis, anti-tank on a flank,
// submachine guns forward, sniper back, medic in the middle). Each man takes cover
// near his spot if there is any, or lies down, and is put on the game's Hold Position mode. From then on
// he is a member of a standing defence: his place is remembered, but he is not held to it (the mod's
// other infantry behaviour, the game and the player's orders all apply, and a man who leaves is let go).
// Where a member is lost, the men beside that place look for better cover, one at a time. Medics stand
// behind; other roles are not told apart yet. The marker's own +X axis points along the drag (the action's
// Rotation -90), so the drag runs along (cos yaw, sin yaw) in the world. A plain click reads yaw -90 and
// scale 1 (within float noise).
// Only the local player's own selected men are ever moved. Build contract:
// research/notes/defend-position-26734796.md.
namespace goh::defend_position {
namespace s = ai_support;
using runtime::Address;
using runtime::Byte;
using runtime::Tick;
using s::read;
using Clock = std::chrono::steady_clock;
using Moment = Clock::time_point;

// The marker entity's name, also its {props} tag (filemod/src/defend_zone.def).
inline constexpr char marker_name[] = "defend_zone";
inline bool is_marker(std::string_view entity_name) {
    return entity_name == marker_name;
}
inline std::atomic<unsigned> stat_markers_seen{};
// The enemy a man is engaging, checked to be a sighting he still holds (the slot can hold a stale one).
inline Address (*engaged)(Address actor, Address brain) = nullptr;

namespace detail {
inline Address scene{};
inline Tick last_scan{};
// Markers stay on the ground (nothing removes them yet), so this must hold a mission's worth.
inline std::array<s::Identity, 512> known{};
inline bool primed{}; // false until the first scan of a scene: markers found then are old ones
inline unsigned known_count{};

inline bool is_known(Address e) {
    for (unsigned i = 0; i < known_count; ++i)
        if (known[i].matches(e)) return true;
    return false;
}
inline Address engaged_subject(Address actor, Address brain) {
    return !brain ? 0 : engaged ? engaged(actor, brain) : read<Address>(brain, 0x3b8);
}
// Makes room by forgetting markers that are gone. False when every remembered marker is still there:
// further markers are then ignored rather than reported again on every scan.
inline bool remember(const s::World& w, Address e) {
    if (known_count == known.size()) {
        unsigned kept = 0;
        for (const auto& k : known)
            if (s::resolve(w, k)) known[kept++] = k; // looked up in the scene: the pointer may be freed
        known_count = kept;
    }
    if (known_count == known.size()) return false;
    known[known_count++] = s::identity(e);
    return true;
}
inline bool has_prop(Address e) {
    const auto props = s::span(read<Address>(e, 0x548), 0x330);
    return s::tag(props, marker_name);
}
// The player's own human soldiers, alive: returns the brain, or 0 for anything else.
inline Address user_human(Address a) {
    if (!(read<Byte>(a, 0x30) & 4) || s::dead_human(a)) return 0;
    const auto brain = read<Address>(a, 0xdc8);
    return brain && read<Address>(brain, 0x38) == a && (read<unsigned>(brain, 0x398) & 3) == 1 ? brain : 0;
}
} // namespace detail

// The radius of the ring the marker shows on the ground, in metres (filemod/src/defend_zone.def).
inline constexpr float ring_metres = 5.f;

// The drag that placed the marker also scales it (action keyword ScaleFromSize: one unit of scale for
// every ring_metres of drag). The scale is not in the entity's own transform; it shows in the world
// bounding box of its placement volume, reached through the pointer at +0x5A8 (min at +8, max at +0x14).
// Unturned, that box is a square of box_side * scale + box_margin (measured in game against markers
// clicked at both ends of the drags, with sides of 364 and 200: within 1 percent each time). A drag
// shorter than ring_metres gives a scale below 1.
// Returns 1 for an undragged marker, 0 if unreadable.
inline constexpr float box_side = 200.f; // filemod/src/defend_zone.def; research/tests/test_filemod.py checks it
inline constexpr float box_margin = 20.f;
inline float drag_scale(Address e, float yaw_rad) {
    const auto box = read<Address>(e, 0x5A8);
    if (!runtime::is_plausible_ptr(box)) return 0.f;
    const auto lo = read<s::Vec3>(box, 0x08), hi = read<s::Vec3>(box, 0x14);
    const auto p = s::pos(e);
    const float wx = hi.x - lo.x, wy = hi.y - lo.y;
    const float turn = std::fabs(std::cos(yaw_rad)) + std::fabs(std::sin(yaw_rad));
    const bool inside = p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y;
    if (!auto_smoke::finite(lo) || !auto_smoke::finite(hi) || !(wx > 0.f) || !(wy > 0.f) || !inside ||
        std::fabs(wx - wy) > .02f * wx)
        return 0.f;
    const float scale = (wx / turn - box_margin) / box_side;
    return scale > 0.f ? scale : 0.f;
}

// Who placed a marker: the men selected when it is first seen. Measured in game: selecting men puts them
// all into one group (brain+0x100, also when they come from several squads) and native 0x91B190 is true
// for one of them. So the placers are every player soldier sharing a group with a flagged one.
struct Placers {
    std::array<Address, 4> groups{};
    unsigned group_count{}, men{};
    bool has(Address group) const {
        return std::find(groups.begin(), groups.begin() + group_count, group) != groups.begin() + group_count;
    }
};
inline Placers placers(const s::World& w) {
    Placers p;
    s::actors(w, [&](Address a) {
        const auto brain = detail::user_human(a);
        if (!brain || !s::native<s::Test>(0x91B190)(brain)) return;
        const auto group = read<Address>(brain, 0x100);
        if (group && !p.has(group) && p.group_count < p.groups.size()) p.groups[p.group_count++] = group;
    });
    if (p.group_count)
        s::actors(w, [&](Address a) {
            if (const auto brain = detail::user_human(a); brain && p.has(read<Address>(brain, 0x100))) ++p.men;
        });
    return p;
}

// ---- The placers walk to posts spread over the area to hold.

namespace policy {
using s::Vec3;
inline constexpr float turn = 6.2831853f;
inline Vec3 along(Vec3 from, Vec3 dir, float distance) {
    return {from.x + dir.x * distance, from.y + dir.y * distance, from.z};
}
// Spot i of n filling a disc evenly, no spot in a row with its neighbours (a sunflower spiral): men in
// a straight, evenly spaced row all fall to one burst or one shell. `phase` turns the whole pattern.
inline Vec3 area_spot(Vec3 centre, float radius, unsigned i, unsigned n, float phase = 0.f) {
    constexpr float golden = 2.3999632f;
    const float r = radius * std::sqrt((static_cast<float>(i) + .5f) / static_cast<float>(n));
    const float a = phase + golden * static_cast<float>(i);
    return {centre.x + r * std::cos(a), centre.y + r * std::sin(a), centre.z};
}
// The area to hold: the ring the player dragged, or for a click wider at `room` square metres a man.
inline constexpr float room = 118.f; // men in the open about 10 m apart
inline float area_radius(unsigned men, float metre) {
    return std::max(ring_metres, std::sqrt(static_cast<float>(men) * room / (turn / 2))) * metre;
}
// A dragged ring is kept as drawn, down to the ring a click shows (ring_least) and to `packed` square
// metres a man (men about 7.5 m apart): 9 m for four men, 13 m for eight, 16 m for twelve, 18 m for
// sixteen. A short drag only to set the facing must not bunch the squad up for one shell.
inline constexpr float ring_least = ring_metres, packed = 66.f;
inline float ring_floor(unsigned men, float metre) {
    return std::max(ring_least, std::sqrt(static_cast<float>(men) * packed / (turn / 2))) * metre;
}
// A click on the ground the men already stand on, with no enemy known, has no front: the defence is
// all-round. `off`: from the middle of the men to the click; `spread`: how far they stand from their middle.
inline bool has_front(float off, float spread, float metre) {
    return off > std::max(3.f * metre, spread);
}
// All-round, every place is judged against an enemy straight out from the centre through it.
inline Vec3 outward(Vec3 centre, Vec3 at, float distance, Vec3 otherwise) {
    const float dx = at.x - centre.x, dy = at.y - centre.y, len = std::hypot(dx, dy);
    return len > 1e-3f ? Vec3{at.x + dx / len * distance, at.y + dy / len * distance, at.z} : otherwise;
}
// The squad's plan of positions. Cover comes first: `places` are the cover places the game offers in
// the area, `usable` when the place shields a man from the threat (and is no mere hiding place out of
// doors). The usable places nearest the centre are taken, at least `cover_gap` apart. Men left over lie in
// the open behind the foremost cover, in staggered rows, and never in front of a man in cover. With
// no usable cover at all, the men fill the area in staggered spots. `facing`: unit vector to the threat.
struct Place {
    Vec3 at;
    int kind;
    bool usable;
};
struct Planned {
    Vec3 at;
    bool cover;
};
inline constexpr float gap = 2.f, lane = 2.f; // metres
// Men in the open: 10 m from every other man, in cover or not (one shell, one man; each may dig a
// foxhole there). Rows are staggered, so 9 m between rows keeps the 10 m. Men in cover: 5 m from one
// another, so a wall holds a man every few places, not the whole squad shoulder to shoulder.
inline constexpr float open_gap = 10.f, cover_gap = 5.f, behind = 9.f, abreast = 10.f;
inline constexpr float close_rows = .3f; // the closest spacing, as a share of that: 3 m
inline constexpr unsigned fine = 6; // spots of the even spread tried for a man in the open, per man
inline constexpr float reach_most = 20.f; // how far from the centre the plan may look for cover, in metres
// What a man in the open must see: `view_enough` of the `view_ranges` (metres out towards the enemy,
// a standing man's chest there) from a crouching man's eyes at his spot.
inline constexpr float view_ranges[]{40.f, 80.f, 120.f};
inline constexpr float view_eye = .9f, view_mark = 1.f;
inline constexpr unsigned view_enough = 2;
// `cover_within`: cover may be taken this far from the centre (a click lets the plan look further out
// for it); the men in the open always lie inside `radius`.
// `sees(at)`: can a man in the open at `at` see towards the enemy? A spot that does is preferred, down
// to three quarters of the spacing; a cover place is not asked (its object stands in the way by design).
template <class Sees>
inline void plan(Vec3 centre, float radius, Vec3 facing, const Place* places, unsigned count, unsigned n,
                 float metre, Planned* out, float cover_within, Sees sees) {
    cover_within = std::max(radius, cover_within);
    const auto clear = [&](Vec3 at, unsigned made) {
        for (unsigned i = 0; i < made; ++i)
            if (std::hypot(out[i].at.x - at.x, out[i].at.y - at.y) < cover_gap * metre) return false;
        return true;
    };
    // For a spot in the open: `apart` from every man placed so far.
    const auto roomy = [&](Vec3 at, unsigned made, float apart) {
        for (unsigned i = 0; i < made; ++i)
            if (std::hypot(out[i].at.x - at.x, out[i].at.y - at.y) < apart * metre) return false;
        return true;
    };
    const Vec3 across{-facing.y, facing.x, 0};
    const auto forward = [&](Vec3 at) { return (at.x - centre.x) * facing.x + (at.y - centre.y) * facing.y; };
    const auto sideways = [&](Vec3 at) { return (at.x - centre.x) * across.x + (at.y - centre.y) * across.y; };
    unsigned made = 0;
    float line = 0; // the foremost cover in use inside the area
    bool lined = false;
    while (made < n) {
        const Place* best = nullptr;
        float best_d = 0;
        for (unsigned i = 0; i < count; ++i) {
            const float d = std::hypot(places[i].at.x - centre.x, places[i].at.y - centre.y);
            if (!places[i].usable || d > cover_within || (best && d >= best_d) || !clear(places[i].at, made)) continue;
            best = &places[i], best_d = d;
        }
        if (!best) break;
        if (best_d <= radius) line = lined ? std::max(line, forward(best->at)) : forward(best->at), lined = true;
        out[made++] = {{best->at.x, best->at.y, centre.z}, true};
    }
    if (!made) { // no cover: the even spread as it is, if every man sees from his spot
        bool all = true;
        for (unsigned i = 0; i < n; ++i) {
            out[i] = {area_spot(centre, radius, i, n), false};
            all = all && sees(out[i].at);
        }
        if (all) return;
    }
    // Nobody is placed outside the area: it is the ring the player drew. And nobody in front of a man
    // in cover, in his line of fire (`lane` to either side); behind the foremost cover is the rule.
    const unsigned covers = made;
    const auto masks = [&](Vec3 at) {
        for (unsigned i = 0; i < covers; ++i)
            if (forward(at) > forward(out[i].at) && std::fabs(sideways(at) - sideways(out[i].at)) < lane * metre)
                return true;
        return false;
    };
    // All-round there is no "behind"; nor with all the cover outside the area: an even spread then.
    const bool front = facing.x != 0.f || facing.y != 0.f;
    const bool rows = front && lined;
    // One spacing for the whole plan, the widest at which all the men fit: rows behind the cover line
    // first (the first a full spacing behind it), then the free spots of a fine even spread that are in
    // nobody's line of fire. Only a ring too small for that brings the men closer together. Spots a man
    // can see from come first: every man on one at the full spacing or at three quarters of it; failing
    // that, as many as there are, and the rest of the men wherever there is room.
    const auto fill = [&](float tight, bool seeing) {
        const float apart = open_gap * tight;
        const unsigned per_row = std::max(1u, static_cast<unsigned>(2 * radius / (abreast * tight * metre)));
        for (unsigned row = 0; rows && made < n; ++row) {
            const float back = line - (open_gap + behind * static_cast<float>(row)) * tight * metre;
            if (back < -radius) break;
            for (unsigned k = 0; k < per_row && made < n; ++k) {
                const float side =
                    (static_cast<float>(k) - static_cast<float>(per_row - 1) / 2 + (row % 2 ? .5f : 0.f)) * abreast *
                    tight * metre;
                const Vec3 at{centre.x + facing.x * back + across.x * side,
                              centre.y + facing.y * back + across.y * side, centre.z};
                if (std::hypot(back, side) <= radius && roomy(at, made, apart) && !masks(at) &&
                    (!seeing || sees(at)))
                    out[made++] = {at, false};
            }
        }
        for (const bool ahead : {false, true}) // behind the cover line before in front of it
            for (unsigned i = 0; i < fine * n && made < n; ++i) {
                const Vec3 at = area_spot(centre, radius, i, fine * n);
                if ((ahead || !rows || forward(at) <= line) && (!front || !masks(at)) && roomy(at, made, apart) &&
                    (!seeing || sees(at)))
                    out[made++] = {at, false};
            }
    };
    struct Pass {
        float tight;
        bool all_see;
    };
    for (const auto [tight, all_see] : {Pass{1.f, true}, Pass{.75f, true}, Pass{1.f, false}, Pass{.75f, false},
                                        Pass{.5f, false}, Pass{close_rows, false}}) {
        if (made == n) break;
        made = covers;
        fill(tight, true);
        if (all_see) continue;
        if (!covers && !made) { // no cover and no spot that sees: the even spread as it is
            for (unsigned i = 0; i < n; ++i) out[i] = {area_spot(centre, radius, i, n), false};
            return;
        }
        fill(tight, false);
    }
    // Still men left: the spots of the even spread, those not in front of a man in cover first, closer
    // and closer together.
    for (const float apart : {open_gap, open_gap * .75f, open_gap / 2, gap, gap / 2, .1f})
        for (const bool anywhere : {false, true})
            for (unsigned i = 0; i < n && made < n; ++i) {
                const Vec3 at = area_spot(centre, radius, i, n);
                if ((anywhere || !front || !masks(at)) && roomy(at, made, apart)) out[made++] = {at, false};
            }
    for (unsigned i = made; i < n; ++i) out[i] = {centre, false}; // never leave a hole
}
inline void plan(Vec3 centre, float radius, Vec3 facing, const Place* places, unsigned count, unsigned n,
                 float metre, Planned* out, float cover_within = 0.f) {
    plan(centre, radius, facing, places, count, n, metre, out, cover_within, [](Vec3) { return true; });
}
// Who goes where. How well a spot suits a role, higher is better; 0 for a rifleman, who takes what
// is left. The spot is given in units of the area's radius: `forward` along the facing (-1 rear to
// 1 front), `side` off that axis (0 to 1), `out` from the centre (0 to 1). With no facing (an
// all-round defence) only `out` counts: medic and sniper inside, the rest on the edge.
enum class Role : Byte { rifle, smg, mg, at, sniper, medic };
// Cover goes to the weapons the position depends on first: `in_cover` outweighs where the spot lies,
// and the claim runs in that order, so one sandbag is the machine gunner's.
inline constexpr Role by_claim[]{Role::mg, Role::at, Role::sniper, Role::medic, Role::smg}; // who picks first
inline constexpr float cover_worth = 4.f; // more than any difference in where a spot lies
inline float suits(Role role, bool facing, float forward, float side, float out, bool in_cover = false) {
    if (role == Role::rifle) return 0.f;
    const float cover = in_cover ? cover_worth : 0.f;
    if (!facing) return cover + (role == Role::medic || role == Role::sniper ? -out : out);
    switch (role) {
        case Role::medic: return cover - out - .5f * std::max(forward, 0.f); // the middle, never the front: every man is near
        case Role::sniper: return cover - forward + .25f * side; // back from the front, off to a side: the long view
        case Role::mg: return cover + .5f * forward - side;       // on the axis, a little forward: the widest arc
        case Role::at: return cover + side - .25f * std::fabs(forward); // a flank: the side shot
        default: return cover + forward;                          // submachine gun: closest to the enemy
    }
}
// The standing defence. Where a man was lost, nobody is sent within loss_metres for loss_seconds, and
// the men holding that close look for a better place. Moving is when a man is most exposed, so: one
// man of the defence at a time, only to cover that is free, screened and clear of the loss, and no
// second look for shift_seconds.
inline constexpr float loss_metres = 4.f, loss_seconds = 60.f, shift_seconds = 30.f;
// A man this far from his place for this long was taken away by another behaviour (the player's
// orders end his post at once). Away and idle for away_seconds, he is sent back; still busy after
// away_most, he leaves the defence.
inline constexpr float away_metres = 6.f, away_seconds = 20.f, away_most = 600.f;
inline constexpr unsigned fetch_most = 3;
inline bool may_shift(bool beside_loss, bool looked_recently, bool another_moving, bool orderable) {
    return beside_loss && !looked_recently && !another_moving && orderable;
}
// The soldier's own decision, taken every tick while he holds his place; the first that applies wins.
// (The player's order comes before all of it: see tick.) What he notices:
struct Senses {
    unsigned shells{};    // heavy impacts within shell_watch of his place in the last duck_seconds
    bool down{};          // he is down for shells already
    bool armour_close{};  // an enemy armoured vehicle seen within armour_close
    bool fights_armour{}; // he carries an anti-tank weapon
    bool shielded{};      // his cover stands between him and that armour
    bool beside_loss{};   // a man of the defence fell close to his place lately
};
enum class Act : Byte { stay, hit_deck, get_up, break_sight, ask_squad };
// Shells: he hits the deck and stays where he is (most of a barrage misses, and a running man is the
// easier victim; owner: "we don't want everyone to abandon positions"), and gets up when it is over.
// Armour close, nothing to fight it with and no cover between them: out of its sight. A man lost beside him: his place may
// have become bad, the squad is asked for a better one. Nothing of that: he stays.
inline Act decide(const Senses& s) {
    if (s.shells) return s.down ? Act::stay : Act::hit_deck;
    if (s.down) return Act::get_up;
    if (s.armour_close && !s.fights_armour && !s.shielded) return Act::break_sight;
    if (s.beside_loss) return Act::ask_squad;
    return Act::stay;
}
// Armour: a man without an anti-tank weapon whose cover does not shield him from it moves to cover
// that does, within armour_reach of where he is, and returns when it has been quiet for armour_quiet.
// With no such cover he lies down where he is: a man running across open ground is the easier target.
// "Shields": the armour is within about 60 degrees of the side his cover was chosen against.
inline constexpr float armour_reach = 15.f;
inline bool same_side(Vec3 from, Vec3 a, Vec3 b) {
    const float ax = a.x - from.x, ay = a.y - from.y, bx = b.x - from.x, by = b.y - from.y;
    const float la = std::hypot(ax, ay), lb = std::hypot(bx, by);
    return la > 1e-3f && lb > 1e-3f && (ax * bx + ay * by) / (la * lb) > .5f;
}
inline constexpr float shell_watch = 45.f, duck_seconds = 10.f, shell_quiet = 25.f;
inline constexpr float armour_close = 60.f, armour_far = 90.f, armour_back = 30.f, armour_quiet = 60.f;
inline constexpr float refuge_reach = 12.f, danger_fresh = 3.f;
enum class Refuge : Byte { none, shells, armour };
// Where to run: away from the danger and away from the enemy, `distance` from `from`.
inline Vec3 refuge(Vec3 from, Vec3 danger, Vec3 enemy, float distance) {
    const auto unit = [](float x, float y) {
        const float len = std::hypot(x, y);
        return len > 1e-3f ? Vec3{x / len, y / len, 0} : Vec3{};
    };
    const Vec3 a = unit(from.x - danger.x, from.y - danger.y), b = unit(from.x - enemy.x, from.y - enemy.y);
    Vec3 dir = unit(a.x + b.x, a.y + b.y);
    if (dir.x == 0.f && dir.y == 0.f) dir = a.x != 0.f || a.y != 0.f ? a : b;
    return along(from, dir, distance);
}
} // namespace policy

struct Post {
    enum class State : Byte { pending, moving, holding, sheltering, building };
    s::Identity man{};
    s::Vec3 spot{};  // his place in the area
    s::Vec3 centre{}; // the area's centre and radius: his cover must lie in or just outside it
    float radius{};
    s::Vec3 threat{}; // where the enemy is, or is expected: he takes cover against this point
    s::Vec3 goal{};  // where he is sent: cover near the spot, else the spot
    s::OrderRef order{};
    Tick since{};
    State state{};
    Byte returns{};
    bool cover{};      // his place is a cover place of the plan
    bool in_cover{};   // he was sent with the game's own cover order
    Tick logged{};     // verbose log only: when his whereabouts were last written
    bool fights_armour{}; // an anti-tank man: he stays when armour comes
    s::Vec3 danger{};  // in a refuge: where the armour was that he hid from
    bool prone{};     // the defence put him prone
    bool lifted{};    // the defence took him off Hold Position for the walk to his place (a man posted in the open)
    bool commanded{}; // the player gave him a command since the marker was placed
    bool needs_hold{}; // he arrived busy: Hold Position is still to be set, once, when he is idle
    bool shifting{}; // this walk takes him away from a place where a man was lost
    Tick looked{};   // when he last looked for a better place; 0 = never
    policy::Refuge refuge{}; // why he left his place for a refuge, while he is going to or in one
    Tick quiet{};            // sheltering: when the danger was last noticed
    Tick idle{};             // holding, away from his place: since when with nothing to do; 0 = not
    Byte fetched{};          // how often he was sent back to his place from such an absence
    Tick ducked{};           // when he hit the deck for shells falling near; 0 = he is not down for shells
    Address cover_job{}; // the game's own move-to-cover order while he walks to cover; compared, never read
    Tick settled{};      // when he got to his place
    bool built{};        // he has had his one try at digging in or putting up the tent
};
inline std::atomic<unsigned> stat_posts{}, stat_moves{}, stat_losses{}, stat_shifts{}, stat_refuges{}, stat_ducks{};
// Set by the host module: what a man is, by what he carries. Unset: everyone is a rifleman.
inline policy::Role (*role_of)(Address) = nullptr;
// Set by the host module: the best free cover within `radius` metres of `spot`, screened from `threat`
// if possible and not `taken`, as a ready MoveToCover order owned by the caller; 0 when there is none.
// With `hiding_ok`, a place where he can only hide also counts.
inline Address (*cover_order)(const s::World&, Address actor, s::Vec3 spot, s::Vec3 threat, float radius,
                              bool (*taken)(s::Vec3), s::Vec3& found, bool hiding_ok) = nullptr;
// Set by the host module: lists the cover places within `radius` metres of `centre`, each judged
// against `threat`, or `all_round` against an enemy straight out from the centre (policy::outward);
// returns how many (at most `max`). Unset or 0: no cover is known.
inline unsigned (*survey)(const s::World&, Address actor, s::Vec3 centre, s::Vec3 threat, bool all_round,
                          float radius, policy::Place* out, unsigned max) = nullptr;
// Set by the host module: from a crouching man's eyes at `at`, how many of policy::view_ranges along
// `dir` (unit) are in plain view: no ground, building or vehicle in between. Unset: all of them.
inline unsigned (*view)(const s::World&, Address actor, s::Vec3 at, s::Vec3 dir) = nullptr;
// Set by the host module: hands over, one at a time, the heavy impacts that have landed since last asked.
inline bool (*next_shell)(s::Vec3& where) = nullptr;
// Set by the host module: the nearest enemy armoured vehicle this man sees within `radius`.
inline bool (*armour_seen)(const s::World&, Address actor, float radius, s::Vec3& where) = nullptr;
// Set by the host module: true while the mod's medic behaviour has work for this man (as the medic or
// as the man handing him a smoke grenade). The defence does not touch him until it is done.
inline bool (*on_errand)(Address actor) = nullptr;
// Set by the host module: true for a man holding an anti-tank weapon. He stays and fights armour.
inline bool (*fights_armour)(Address actor) = nullptr;
// The reactions of the standing defence, each switched on its own. Off: the men are placed, put on
// Hold Position and left alone (the game and the mod's other infantry behaviour still apply).
inline bool react_shells{}, react_armour{}, react_losses{};
// Men left in the open dig the game's own foxhole; a medic who carries a tent kit puts up the game's own
// medic rally tent. Both through the game's own order, at the game's own price.
inline bool dig_foxholes{}, raise_tent{};
// How far from his spot a man may take cover, and how far out the enemy is assumed to be, in metres.
inline constexpr float cover_reach = 15.f, threat_range = 60.f;
// Set by the host module: puts a man on his belly. Used for a man who found no cover: nobody stays standing.
inline void (*go_prone)(Address actor) = nullptr;
inline void (*stand_up)(Address actor) = nullptr; // back on his feet
inline void (*crouch)(Address actor) = nullptr;   // up on one knee, behind his cover

namespace detail {
inline constexpr unsigned max_men = 32;
// A post is made up to half a second of game time after its marker was placed (longer in real time
// when the game is paused or slowed). The men the player has commanded in between, while a marker
// lay there that no post has been made for yet: their order came after the marker and stands.
inline std::array<Address, 128> ordered_since{};
inline unsigned ordered_count{};
inline Moment marker_looked{};
inline bool marker_waiting{};
inline bool tent_made{};  // a medic tent has been started,
inline s::Vec3 tent_for{}; // for the defence with this centre: it gets no second one
inline bool ordered(Address actor) {
    return std::find(ordered_since.begin(), ordered_since.begin() + ordered_count, actor) !=
           ordered_since.begin() + ordered_count;
}
inline std::array<Post, 64> posts{};
inline unsigned post_count{};

inline Post* post_of(Address actor) {
    for (unsigned i = 0; i < post_count; ++i)
        if (posts[i].man.matches(actor)) return &posts[i];
    return nullptr;
}
inline bool near_xy(s::Vec3 a, s::Vec3 b, float radius) { // posts carry the marker's height, not the ground's
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) <= radius * radius;
}
inline void drop(Post* p) {
    p->order.abandon();
    *p = posts[--post_count];
    posts[post_count] = {};
}
// For cover_order: is this place within 1.2 m of another man's goal? `claimant` is the man asking.
inline const Post* claimant{};
inline float claim_radius{};
inline bool taken(s::Vec3 place) {
    for (unsigned i = 0; i < post_count; ++i)
        if (&posts[i] != claimant && near_xy(posts[i].goal, place, claim_radius)) return true;
    return false;
}
// Places where a holding man was lost.
struct Loss {
    s::Vec3 at{};
    Tick when{};
    bool live{};
};
inline std::array<Loss, 16> losses{};
inline unsigned next_loss{};
// Set by sweep() for the plain-function callbacks below: the time, how long a loss counts, its radius.
inline Tick now{}, loss_ticks{}, last_sweep{};
inline float loss_radius{};
inline bool lost_near(s::Vec3 place) {
    for (const auto& l : losses)
        if (l.live && now - l.when < loss_ticks && near_xy(l.at, place, loss_radius)) return true;
    return false;
}
// Also for cover_order: a place the claimant may not have. Cover more than `area_slack` outside his
// area is no part of the position.
inline float area_slack{};
inline bool taken_or_lost(s::Vec3 place) {
    if (claimant && claimant->radius > 0.f && !near_xy(claimant->centre, place, claimant->radius + area_slack))
        return true;
    return taken(place) || lost_near(place);
}
inline bool someone_shifting() {
    for (unsigned i = 0; i < post_count; ++i)
        if (posts[i].shifting) return true;
    return false;
}
// Twice a second: a holding man who died or is gone leaves a loss at his place.
inline void sweep(const s::World& w) {
    now = w.now;
    loss_ticks = w.duration(policy::loss_seconds);
    loss_radius = policy::loss_metres * w.length;
    if (last_sweep && w.now - last_sweep < w.duration(.5f)) return;
    last_sweep = w.now;
    for (unsigned i = post_count; i-- > 0;) {
        const auto man = s::resolve(w, posts[i].man);
        if (man && !s::dead_human(man)) continue;
        if (posts[i].state == Post::State::holding) {
            losses[next_loss++ % losses.size()] = {posts[i].goal, w.now, true};
            ++stat_losses;
            log::write(log::Level::verbose, "DEFEND-LOSS at=(%.0f %.0f)", static_cast<double>(posts[i].goal.x),
                       static_cast<double>(posts[i].goal.y));
        }
        drop(&posts[i]);
    }
}
inline Address find_cover(const s::World& w, Address actor, Post* p, float radius, s::Vec3& found) {
    if (!cover_order || !s::live_runtime(w)) return 0;
    claimant = p;
    claim_radius = 1.2f * w.length;
    area_slack = 3.f * w.length;
    return cover_order(w, actor, p->spot, p->threat, radius, taken_or_lost, found, false);
}
// Where shells fell and where enemy armour was seen, by any member, for the last minute or so.
struct Sighting {
    s::Vec3 at{};
    Tick when{};
    bool live{};
};
inline std::array<Sighting, 32> impacts{};
inline std::array<Sighting, 8> armour{};
inline unsigned next_impact{}, next_armour{};
// A sighting within `same` of a fresh one is the same thing: a shell already counted, or (`moving`) a
// vehicle, whose entry then follows it.
template <std::size_t N>
inline void remember(std::array<Sighting, N>& list, unsigned& next, const s::World& w, s::Vec3 at, float same,
                     bool moving) {
    for (auto& s : list)
        if (s.live && near_xy(s.at, at, same) && w.now - s.when < w.duration(2.5f)) {
            if (moving) s = {at, w.now, true};
            return;
        }
    list[next++ % N] = {at, w.now, true};
}
// Sightings within `radius` of `at` in the last `seconds`: how many, their centre, the nearest.
template <std::size_t N>
inline unsigned recent(const std::array<Sighting, N>& list, const s::World& w, s::Vec3 at, float radius,
                       float seconds, s::Vec3& centre, float& nearest) {
    unsigned n = 0;
    centre = {};
    nearest = radius;
    for (const auto& s : list) {
        if (!s.live || w.now - s.when >= w.duration(seconds) || !near_xy(s.at, at, radius)) continue;
        ++n;
        centre = {centre.x + s.at.x, centre.y + s.at.y, 0};
        nearest = std::min(nearest, std::hypot(s.at.x - at.x, s.at.y - at.y));
    }
    if (n) centre = {centre.x / static_cast<float>(n), centre.y / static_cast<float>(n), at.z};
    return n;
}
// Collects the heavy impacts heard since the last call, for all the men. Twice a second.
inline Tick last_listen{};
inline void listen(const s::World& w) {
    if (!react_shells || (last_listen && w.now - last_listen < w.duration(.5f))) return;
    last_listen = w.now;
    s::Vec3 where{};
    while (next_shell && next_shell(where)) {
        remember(impacts, next_impact, w, where, .5f * w.length, false);
        log::write(log::Level::verbose, "DEFEND-IMPACT at=(%.0f %.0f)", static_cast<double>(where.x),
                   static_cast<double>(where.y));
    }
}
inline bool permit(const s::World&, Address actor, Address order) {
    const auto* p = post_of(actor);
    return p && p->order.get() == order;
}
// Gives every placer a post for this marker. The nearest free man takes each spot in turn.
inline void assign(const s::World& w, Address e) {
    const Placers by = placers(w);
    const unsigned local = s::live_runtime(w) ? read<Byte>(w.base, runtime::table().glob.local_player) : 0u;
    std::array<Address, max_men> men{};
    unsigned n = 0;
    s::Vec3 enemy{};
    unsigned sightings = 0;
    if (by.group_count)
        s::actors(w, [&](Address a) {
            const auto brain = user_human(a);
            if (!brain || !by.has(read<Address>(brain, 0x100)) || n == men.size()) return;
            if (s::live_runtime(w) && s::owner(a) != local) return;
            men[n++] = a;
            if (const auto target = detail::engaged_subject(a, brain)) { // the enemy this man is engaging
                const auto at = read<std::array<float, 2>>(target, 0x28);
                if (std::isfinite(at[0]) && std::isfinite(at[1]) && (at[0] != 0.f || at[1] != 0.f)) {
                    enemy = {enemy.x + at[0], enemy.y + at[1], 0};
                    ++sightings;
                }
            }
        });
    if (!n) {
        log::write(log::Level::verbose, "DEFEND-ASSIGN nobody selected");
        return;
    }
    using policy::Role;
    std::array<Role, max_men> roles{};
    std::array<bool, max_men> placed{};
    s::Vec3 from{};
    for (unsigned i = 0; i < n; ++i) {
        roles[i] = role_of ? role_of(men[i]) : Role::rifle;
        const auto at = s::pos(men[i]);
        from = {from.x + at.x / static_cast<float>(n), from.y + at.y / static_cast<float>(n), 0};
    }
    const auto m = read<std::array<float, 9>>(e, 0x50);
    const float yaw = std::atan2(m[1], m[0]);
    const s::Vec3 origin = s::pos(e), dir{std::cos(yaw), std::sin(yaw), 0};
    const float metre = w.length;
    float spread = 0;
    for (unsigned i = 0; i < n; ++i) {
        const auto at = s::pos(men[i]);
        spread = std::max(spread, std::hypot(at.x - from.x, at.y - from.y));
    }
    // A click leaves the action's own turn (a quarter turn back); a drag's turn snaps to 10 degrees. So
    // a drag in exactly that one direction reads as a click.
    const float scale = drag_scale(e, yaw);
    const bool dragged = std::fabs(yaw + policy::turn / 4) > .09f || (scale > 0.f && std::fabs(scale - 1.f) > .02f);
    // The ring the player dragged out is the area (its edge was under the cursor); a click leaves the
    // size to the plan.
    const bool sized = dragged && scale > 0.f;
    const float radius = sized ? std::max(ring_metres * scale * metre, policy::ring_floor(n, metre))
                               : policy::area_radius(n, metre);
    // One threat direction for the whole position: where the drag points; for a click, the enemy the
    // men are engaging; with none known, away from where the men are coming from.
    const auto towards = [&](s::Vec3 a, s::Vec3 b, s::Vec3 otherwise) {
        const float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot(dx, dy);
        return len > metre ? s::Vec3{dx / len, dy / len, 0} : otherwise;
    };
    if (sightings) enemy = {enemy.x / static_cast<float>(sightings), enemy.y / static_cast<float>(sightings), origin.z};
    // A click on the ground the men stand on, with no enemy known, has no front: an all-round defence.
    const bool has_facing =
        dragged || sightings || policy::has_front(std::hypot(origin.x - from.x, origin.y - from.y), spread, metre);
    const s::Vec3 facing = dragged      ? dir
                           : sightings  ? towards(origin, enemy, dir)
                           : has_facing ? towards(from, origin, dir)
                                        : s::Vec3{};
    // A drag is the player's word on where the enemy comes from, also when the men are fighting someone.
    // All-round, each place has its own: straight out from the centre.
    const s::Vec3 threat =
        sightings && !dragged ? enemy : policy::along(origin, has_facing ? facing : dir, threat_range * metre);
    // The plan: cover first. For a click it looks further out, step by step, while men are left without
    // cover, and keeps a wider search only when it gives more men cover. A dragged ring is kept as drawn.
    static std::array<policy::Place, 192> places;
    std::array<policy::Planned, max_men> planned{}, wider_plan{};
    std::array<bool, max_men> used{};
    // The search asks the game for places a man can reach: asked for one who can walk there.
    Address scout = men[0];
    for (unsigned i = 0; i < n; ++i)
        if (!s::live_runtime(w) || s::autonomous(men[i], false)) {
            scout = men[i];
            break;
        }
    // What each spot in the open can see, asked once a spot. All-round, a man looks straight out.
    struct Seen {
        s::Vec3 at;
        bool sees;
    };
    std::array<Seen, 512> seen{};
    unsigned seen_count = 0;
    const auto sees = [&](s::Vec3 at) {
        if (!view || !s::live_runtime(w)) return true;
        for (unsigned i = 0; i < seen_count; ++i)
            if (seen[i].at.x == at.x && seen[i].at.y == at.y) return seen[i].sees;
        const unsigned clear = view(w, scout, at, has_facing ? facing : towards(origin, at, dir));
        const bool ok = clear >= policy::view_enough;
        log::write(log::Level::verbose, "DEFEND-VIEW at=(%.0f %.0f) clear=%u", static_cast<double>(at.x),
                   static_cast<double>(at.y), clear);
        if (seen_count < seen.size()) seen[seen_count++] = {at, ok};
        return ok;
    };
    unsigned found = 0, covered = 0;
    float reach = radius;
    for (const float wider : {1.f, 1.5f, 2.f}) {
        const float out = std::min(radius * wider, std::max(radius, policy::reach_most * metre));
        const unsigned seen_places = survey && s::live_runtime(w)
                                  ? survey(w, scout, origin, threat, !has_facing, out / metre, places.data(),
                                           static_cast<unsigned>(places.size()))
                                  : 0;
        policy::plan(origin, radius, facing, places.data(), seen_places, n, metre, wider_plan.data(), out, sees);
        unsigned in_cover = 0;
        for (unsigned i = 0; i < n; ++i) in_cover += wider_plan[i].cover;
        if (wider == 1.f || in_cover > covered) planned = wider_plan, reach = out, found = seen_places, covered = in_cover;
        if (sized || covered == n || !survey || out >= policy::reach_most * metre) break;
    }
    unsigned covers = 0;
    const auto post_at = [&](unsigned man, unsigned spot) {
        placed[man] = used[spot] = true;
        if (auto* old = post_of(men[man])) {
            if (old->prone && stand_up && s::live_runtime(w) && s::autonomous(men[man], false)) stand_up(men[man]);
            drop(old);
        }
        if (post_count == posts.size()) return;
        Post& post = posts[post_count++];
        post = {};
        post.man = s::identity(men[man]);
        post.spot = post.goal = planned[spot].at;
        post.cover = planned[spot].cover;
        post.centre = origin;
        post.radius = reach;
        post.threat = has_facing ? threat : policy::outward(origin, post.spot, threat_range * metre, threat);
        post.fights_armour = roles[man] == Role::at;
        post.since = w.now;
        // Placing the marker gives the men no command (measured in game). One that reached him after
        // the marker was placed is the player's later word, and stands.
        post.commanded = ordered(men[man]);
        covers += post.cover;
        ++stat_posts;
        static constexpr const char* names[]{"rifle", "smg", "mg", "at", "sniper", "medic"};
        log::write(log::Level::verbose, "DEFEND-ROLE man=%u %s %s spot=(%.0f %.0f) ordered_since=%u",
                   read<unsigned>(men[man], 0xC0), names[static_cast<unsigned>(roles[man])],
                   post.cover ? "cover" : "open", static_cast<double>(post.spot.x), static_cast<double>(post.spot.y),
                   post.commanded ? 1u : 0u);
    };
    // The specialists pick first, each the free position that suits him best.
    for (const Role role : policy::by_claim)
        for (unsigned k = 0; k < n; ++k) {
            if (roles[k] != role) continue;
            unsigned best = n;
            float best_score = 0;
            for (unsigned i = 0; i < n; ++i) {
                if (used[i]) continue;
                const float dx = (planned[i].at.x - origin.x) / reach, dy = (planned[i].at.y - origin.y) / reach;
                const float score = policy::suits(role, has_facing, dx * facing.x + dy * facing.y,
                                                  std::fabs(dx * facing.y - dy * facing.x), std::hypot(dx, dy),
                                                  planned[i].cover);
                if (best == n || score > best_score) best = i, best_score = score;
            }
            if (best != n) post_at(k, best);
        }
    // The riflemen share what is left: the nearest free man takes each position in turn, cover first.
    for (unsigned i = 0; i < n; ++i) {
        if (used[i]) continue;
        unsigned best = n;
        float best_d = 0;
        for (unsigned k = 0; k < n; ++k) {
            if (placed[k]) continue;
            const float d = auto_smoke::distance2(s::pos(men[k]), planned[i].at);
            if (best == n || d < best_d) best = k, best_d = d;
        }
        if (best != n) post_at(best, i);
    }
    unsigned blind = 0; // men in the open who do not see towards the enemy from their spot
    for (unsigned i = 0; i < n; ++i) blind += !planned[i].cover && !sees(planned[i].at);
    log::write(log::Level::verbose,
               "DEFEND-ASSIGN %s scale=%.2f men=%u radius=%.1f metre=%.2f centre=(%.0f %.0f) facing=(%.2f %.2f) "
               "threat=(%.0f %.0f) places=%u cover=%u open=%u enemy_seen_by=%u spots_looked=%u blind=%u",
               sized ? "sized" : dragged ? "dragged" : has_facing ? "clicked" : "all-round", static_cast<double>(scale), n, static_cast<double>(reach), static_cast<double>(metre),
               static_cast<double>(origin.x), static_cast<double>(origin.y), static_cast<double>(facing.x),
               static_cast<double>(facing.y), static_cast<double>(threat.x), static_cast<double>(threat.y), found,
               covers, n - covers, sightings, seen_count, blind);
}
inline void report(const s::World& w, Address e) {
    const auto m = read<std::array<float, 12>>(e, 0x50); // 3x3 rotation, then the position (+0x74)
    const float yaw = std::atan2(m[1], m[0]);
    const bool live = s::live_runtime(w);
    const Placers by = live ? placers(w) : Placers{};
    const auto exts = s::span(read<Address>(e, 0x578), 0);
    const long long ext_count =
        exts.valid(sizeof(Address), 1024) ? static_cast<long long>((exts.end - exts.first) / sizeof(Address)) : -1;
    const unsigned local_player = live ? read<Byte>(w.base, runtime::table().glob.local_player) : 0u;
    log::write(log::Level::verbose,
               "DEFEND-PROBE marker #%u ptr=0x%llx id=%u flags30=0x%02x flags38=0x%x yaw_deg=%.1f "
               "m=[%.3f %.3f %.3f | %.3f %.3f %.3f | %.3f %.3f %.3f] pos=(%.1f %.1f %.1f) "
               "prop=%d extenders=%lld placer_groups=%u placer_men=%u local_player=%u",
               stat_markers_seen.load(), static_cast<unsigned long long>(e), read<unsigned>(e, 0xC0),
               static_cast<unsigned>(read<Byte>(e, 0x30)), read<unsigned>(e, 0x38),
               yaw * 57.29578f, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11],
               has_prop(e) ? 1 : 0, ext_count, by.group_count, by.men,
               local_player);
}
} // namespace detail

inline void reset() {
    detail::scene = 0;
    detail::last_scan = 0;
    detail::known_count = 0;
    detail::primed = false;
    for (unsigned i = 0; i < detail::post_count; ++i) detail::posts[i].order.abandon();
    detail::posts = {};
    detail::post_count = 0;
    detail::impacts = {};
    detail::armour = {};
    detail::next_impact = detail::next_armour = 0;
    detail::losses = {};
    detail::next_loss = 0;
    detail::last_sweep = detail::last_listen = 0;
    detail::ordered_count = 0;
    detail::tent_made = false;
    detail::marker_waiting = false;
    detail::marker_looked = {};
    stat_markers_seen = 0;
}
// Finds markers not seen before and passes each to `found`. Scans at most twice a second of game time.
template <class Found> inline void scan(const s::World& w, Found found) {
    namespace d = detail;
    const auto current = s::entity_scene(w);
    if (current != d::scene || w.now < d::last_scan) {
        reset();
        d::scene = current;
    }
    if (!current || w.now - d::last_scan < w.duration(.5f)) return;
    d::last_scan = w.now;
    s::entities(w, [&](Address e) {
        if (!is_marker(s::native_string(e + 0xF0)) || d::is_known(e) || !d::remember(w, e)) return;
        if (!d::primed) return; // there before a load or scene change: an old order, not a new one
        ++stat_markers_seen;
        found(e);
    });
    d::primed = true;
    d::ordered_count = 0; // every marker has its posts now
    d::marker_waiting = false;
}
// Call from the serial actor callback, for every actor.
// For the game's idle regroup (see tactical_infantry::follower): a man holding a post, or sheltering
// from it, is not walked back to his squad leader. Game thread only, like tick.
inline bool keeps_place(Address actor) {
    const auto* p = detail::post_of(actor);
    return p && (p->state == Post::State::holding || p->state == Post::State::sheltering || p->state == Post::State::building) &&
           !p->commanded;
}
// A command of the player's reached the man (tactical_infantry::commanded): his post ends at his next
// tick, and from this moment he follows his squad again.
inline void on_command(Address actor) {
    namespace d = detail;
    if (auto* p = d::post_of(actor)) p->commanded = true;
    // Is a marker lying there that the next look will make posts for? Looked up once for all the men
    // of one command (they come in the same instant).
    if (const auto now = Clock::now(); now - d::marker_looked > std::chrono::milliseconds(20)) {
        d::marker_looked = now;
        d::marker_waiting = false;
        s::World w{};
        if (d::primed && auto_smoke::world(s::base, w) && s::entity_scene(w) == d::scene)
            s::entities(w, [&](Address e) {
                d::marker_waiting = d::marker_waiting || (is_marker(s::native_string(e + 0xF0)) && !d::is_known(e));
            });
    }
    if (d::marker_waiting && d::ordered_count < d::ordered_since.size() && !d::ordered(actor))
        d::ordered_since[d::ordered_count++] = actor;
}
// The game's own building orders (interface/action/fortify.set), started for one man as the panel button
// starts them: the same order object, so the game's price, tools and "may he build this" rules hold.
// Mapped in research/notes/defend-position-26734796.md.
namespace build {
inline constexpr float dig_after = 20.f, build_most = 120.f; // seconds
inline constexpr float tent_back = 3.f, tent_clear = 3.f;    // metres
inline Address action(const char* name) {
    alignas(16) std::byte file[0x80]{};
    s::native<void (*)(void*, const char*)>(0x564E40)(file, name);
    const Address found = s::native<Address (*)(void*)>(0xB7B320)(file);
    s::native<void (*)(void*)>(0x565010)(file);
    return found;
}
// On his list of things he can build (or his list is empty), or he carries the tool for it.
inline bool may(Address action, Address actor) {
    return s::native<bool (*)(Address, Address)>(0x1B6DC0)(action, actor);
}
// Does he carry the tool the action asks for (a shovel for a foxhole, a tent kit for the tent)? The
// game's own answer, as the second half of 0x1B6DC0 gives it; an action that names no tool: yes.
// Without this a man with no shovel gets up, finds he cannot dig and lies down again.
inline bool has_tool(Address action, Address actor) {
    if (read<Address>(action, 0x3E0) == read<Address>(action, 0x3E8)) return true;
    const Address box = s::native<Address (*)(Address)>(0x7E0420)(actor);
    if (!box) return false;
    alignas(16) std::byte found[0x340]{}, items[0x80]{}, scratch[0x80]{};
    s::native<void (*)(void*)>(0x565830)(found);
    s::native<void (*)(void*, Address)>(0x7E1CE0)(items, box);
    if (s::native<bool (*)(void*, Address, int, void*)>(0x7E2220)(items, action + 0xC8, 0, scratch)) {
        const Address item = read<Address>(s::native<Address (*)(void*)>(0x7E2030)(items));
        s::native<void (*)(void*, Address)>(0x565D30)(found, item + 0xEC8);
    }
    s::native<void (*)(void*)>(0x7E1EC0)(items);
    Address first{}, last{};
    std::memcpy(&first, found + 0x318, sizeof(first));
    std::memcpy(&last, found + 0x320, sizeof(last));
    s::native<void (*)(void*)>(0x565A30)(found);
    return first != last;
}
// One piece at `at`, turned towards `towards`. True: he has the order.
inline bool start(Address action, Address actor, s::Vec3 at, s::Vec3 towards) {
    alignas(16) std::byte params[0xA8]{};
    s::native<Address (*)(void*)>(0x7A7050)(params);
    s::native<void (*)(void*, const s::Vec3*)>(0x7A7200)(params, &at);
    std::memcpy(params + 0x10, &towards, sizeof(towards));
    Byte one_turned = 0x20;
    bool given = false;
    if (Address plan = s::native<Address (*)(std::size_t)>(0x662D40)(0x390)) {
        s::native<Address (*)(Address, int, void*, Address, float, bool, int, Address)>(0x8FEC20)(
            plan, 0, params, action + 0x890, read<float>(action, 0x8B8), true, 1, action + 0x8D0);
        const Address order = s::native<Address (*)(float, Address, Address, Byte*)>(0x8FFF60)(
            read<float>(action, 0x8C8), plan, action, &one_turned);
        const struct {
            std::uint32_t how;
            std::int32_t tag;
        } as_ordered{5, read<std::int32_t>(s::base, 0x1584508)};
        given = order && s::native<Address (*)(Address, Address, const void*)>(0x8047C0)(actor, order, &as_ordered);
        // Our own hold on the plan; the order has its own.
        auto* holds = reinterpret_cast<std::atomic<std::int32_t>*>(plan + 8);
        if (holds->fetch_sub(1) == 1 && (read<Byte>(plan, 0xC) & 1)) {
            if (read<Byte>(plan, 0xC) & 2)
                s::native<void (*)(Address)>(0x662AC0)(plan);
            else
                read<void (*)(Address, unsigned)>(read<Address>(plan))(plan, 1);
        }
    }
    s::native<void (*)(void*)>(0x565010)(params + 0x30);
    s::native<void (*)(void*)>(0xB8EE0)(params + 0x20);
    return given;
}
} // namespace build
inline void tick(const s::World& w, Address actor) {
    namespace d = detail;
    scan(w, [&](Address e) {
        if (log::enabled(log::Level::verbose)) d::report(w, e);
        // Single-player only: on a multiplayer host nothing tells whose marker this is.
        if (runtime::is_host_emit(s::base)) {
            log::write(log::Level::summary, "Defend position: ignored, it works in single-player only");
            return;
        }
        d::assign(w, e);
    });
    if (!d::post_count) return;
    d::sweep(w);
    d::listen(w);
    auto* p = d::post_of(actor);
    if (!p) return;
    const auto note = [&](const char* what) { // the verification scripts read these lines
        if (!log::enabled(log::Level::verbose)) return;
        const auto at = s::pos(actor);
        const auto brain = read<Address>(actor, 0xdc8);
        const bool live = s::live_runtime(w) && brain;
        const Address root = live ? read<Address>(brain, 0xF0) : 0;
        const Address group = live ? read<Address>(brain, 0x100) : 0;
        const Address chassis = live ? read<Address>(actor, 0xde0) : 0;
        Address child = root ? auto_smoke::orders::active_child(s::base, root) : 0;
        if (const Address inner = child ? auto_smoke::orders::active_child(s::base, child) : 0) child = inner;
        log::write(log::Level::verbose,
                   "DEFEND-POST man=%u %s at=(%.0f %.0f %.0f) post=(%.0f %.0f) mode=%u free=%d order=%llx/%llx flags=%08x "
                   "lead=%u pose=%d/%d/%d",
                   read<unsigned>(actor, 0xC0), what, static_cast<double>(at.x), static_cast<double>(at.y),
                   static_cast<double>(at.z), static_cast<double>(p->goal.x), static_cast<double>(p->goal.y),
                   live ? (read<unsigned>(brain, 0x398) >> 12) & 3 : 0u, live && s::free_slot(actor) ? 1 : 0,
                   static_cast<unsigned long long>(root ? read<Address>(root) - s::base : 0),
                   static_cast<unsigned long long>(child ? read<Address>(child) - s::base : 0),
                   live ? read<unsigned>(brain, 0x39C) : 0u,
                   group && read<Address>(group, 0xa8) ? read<unsigned>(read<Address>(group, 0xa8), 0xC0) : 0u,
                   chassis ? read<int>(chassis, 0x2c) : -1, chassis ? read<int>(chassis, 0x30) : -1,
                   chassis ? read<int>(chassis, 0x64) : -1);
    };
    const auto walking = [&](const char* what) {
        note(what);
        p->ducked = 0;
        p->state = Post::State::moving;
        p->since = w.now;
        ++stat_moves;
    };
    const auto again = [&](const char* what) {
        note(what);
        ++p->returns;
        p->state = Post::State::pending;
        p->since = w.now;
    };
    const auto release = [&](const char* what) {
        note(what);
        // He never got to his place: a Hold Position the defence lifted for the walk is given back,
        // unless the player has ordered him elsewhere (the setter would end that order).
        if (p->lifted && !p->commanded && s::live_runtime(w) && s::autonomous(actor, false) && s::free_slot(actor) &&
            ((read<unsigned>(read<Address>(actor, 0xdc8), 0x398) >> 12) & 3) == 0)
            s::native<void (*)(Address, int)>(0x91B980)(read<Address>(actor, 0xdc8), 1);
        d::drop(p);
    };
    // Direct control, an inhibited or wounded man: is he ours to order at all?
    const auto ours = [&] { return !s::live_runtime(w) || s::autonomous(actor, false); };
    const s::Vec3 at = s::pos(actor);
    const float L = w.length;
    // Every member reports what he notices, for all of them.
    const auto watch = [&] {
        s::Vec3 where{};
        if (armour_seen && armour_seen(w, actor, policy::armour_far * L, where))
            d::remember(d::armour, d::next_armour, w, where, 8.f * L, true);
    };
    // The game's movement mode (0 free, 1 hold, 2 zone), through its own setter. A man on Hold Position
    // walks back to where it was set, so it is lifted for a walk the defence orders and set again on
    // arrival. The setter ends the active order: call it before attaching one.
    const auto mode = [&] { return (read<unsigned>(read<Address>(actor, 0xdc8), 0x398) >> 12) & 3; };
    const auto set_mode = [&](int to) {
        if (s::live_runtime(w)) s::native<void (*)(Address, int)>(0x91B980)(read<Address>(actor, 0xdc8), to);
    };
    // Leaves his place for a refuge `distance` metres off, in cover if there is any.
    const auto take_refuge = [&](policy::Refuge why, s::Vec3 danger, float distance, const char* what) {
        if (!s::free_slot(actor) || !ours()) return false;
        const bool armour = why == policy::Refuge::armour;
        // From armour: only to cover that shields from it, close by. Otherwise `distance` away.
        const s::Vec3 target = armour ? at : policy::refuge(at, danger, p->threat, distance * L);
        s::Vec3 found{};
        d::claimant = p;
        d::claim_radius = 1.2f * L;
        const Address job = cover_order && s::live_runtime(w)
                                ? cover_order(w, actor, target, danger, armour ? policy::armour_reach : policy::refuge_reach,
                                              d::taken, found, armour)
                                : 0;
        if (!job && armour) return false;
        // Hold Position has an anchor he would walk back to: lifted only now that he has somewhere to go.
        if (s::live_runtime(w) && mode() == 1) set_mode(0);
        if (job) {
            s::attach(actor, p->cover_job = job);
            p->goal = found;
        } else if (s::move(actor, target, d::permit, p->order)) {
            p->cover_job = 0;
            p->goal = target;
        } else {
            return false;
        }
        p->refuge = why;
        p->danger = danger;
        p->shifting = false;
        ++stat_refuges;
        walking(what);
        return true;
    };
    const auto flee = [&] {
        s::Vec3 tank{};
        // In his refuge: on again only when the armour has come round to another side of it.
        if (react_armour && !p->fights_armour && armour_seen && armour_seen(w, actor, policy::armour_close * L, tank) &&
            !(p->refuge == policy::Refuge::armour && policy::same_side(at, tank, p->danger)))
            return take_refuge(policy::Refuge::armour, tank, policy::armour_back, "armour close, getting out of sight");
        return false;
    };
    // The player's order comes first.
    if (p->commanded) {
        // He goes as he would have without the defence: on his feet, not crawling.
        if (p->prone && stand_up && s::live_runtime(w) && ours()) stand_up(actor);
        release("released: the player gave an order");
        return;
    }
    // A man the player takes under direct control is the player's from then on.
    if (const Address chassis = s::live_runtime(w) ? read<Address>(actor, 0xde0) : 0;
        chassis && read<int>(chassis, 0x18)) {
        release("released: under direct control");
        return;
    }
    switch (p->state) {
    case Post::State::pending:
        if (s::free_slot(actor) && ours()) {
            // A man already on Hold Position (an earlier defence) would walk back to where it was set.
            if (s::live_runtime(w) && mode() == 1) set_mode(0), p->lifted = true;
            // Cover near his spot, if there is any; the open spot itself otherwise.
            p->goal = p->spot;
            s::Vec3 found{};
            p->in_cover = false;
            // His place in the plan is a cover place: the game's own order for the place right there.
            if (p->cover && (p->cover_job = d::find_cover(w, actor, p, 1.5f, found))) {
                // He walks there and takes up the cover's posture and facing.
                s::attach(actor, p->cover_job);
                p->goal = found;
                p->in_cover = true;
                walking("sent to cover");
            } else if (s::move(actor, p->goal, d::permit, p->order)) {
                walking("sent");
            } else {
                release("refused");
            }
        } else if (w.now - p->since > w.duration(p->returns ? 2.f : 15.f)) {
            // Still busy with something else. A man being sent BACK to his post who is busy this long
            // has a new order from the player: let him go at once, or he would be fetched back later.
            release(p->returns ? "released by another order" : "lapsed");
        }
        break;
    case Post::State::moving:
        if (p->cover_job ? s::current_order(actor, p->cover_job) : p->order.get() != 0) break;
        p->cover_job = 0;
        if (p->refuge != policy::Refuge::none) {
            if (!s::free_slot(actor)) { // the player or another behaviour gave him something else to do
                release("released on the way to a refuge");
                break;
            }
            // The walk to a refuge ended, there or short of it: he shelters where he is.
            if (go_prone && s::live_runtime(w) && ours()) go_prone(actor);
            if (s::live_runtime(w) && ours() && mode() == 0) set_mode(1); // hold here, not back there
            note("sheltering");
            p->goal = at;
            p->state = Post::State::sheltering;
            p->since = p->quiet = p->looked = w.now;
            break;
        }
        // The walk ended. Near the post: arrived. Elsewhere and idle: something cut it short. Elsewhere
        // under an order: the player gave another one.
        if (d::near_xy(at, p->goal, 3.f * w.length)) {
            // In position. From here the mod's own infantry behaviour and the game take over: there is
            // no lock on the man.
            const bool open = !p->in_cover;
            p->prone = open && go_prone && s::live_runtime(w) && ours() && s::free_slot(actor);
            if (p->prone) go_prone(actor);
            // The game's own Hold Position mode (the setter behind the panel button: brain, mode
            // 0 free / 1 hold / 2 zone) keeps the squad's battle logic from walking him out again. The
            // player switches it back with the usual button.
            // Only for an idle man still on free movement: the setter ends the active order, and a man
            // the player put on Move in Zone keeps that.
            // The squad may have switched his follow flag on while he walked (keeps_place only answers
            // for a man in position): off again, through the game's setter, so that no state of his
            // reads it and walks him to the leader. From here on the hooks keep it off.
            if (const Address brain = s::live_runtime(w) && ours() ? read<Address>(actor, 0xdc8) : 0)
                s::native<void (*)(Address, Byte)>(0x91B360)(brain, 0);
            p->needs_hold = s::live_runtime(w) && mode() == 0;
            if (p->needs_hold && s::free_slot(actor) && ours()) set_mode(1), p->needs_hold = false;
            p->lifted = false;
            // He stays a member of the defence: his place is remembered, he is not held to it.
            note(open ? "in position, prone in the open" : "in position");
            p->state = Post::State::holding;
            p->since = p->settled = w.now;
            p->shifting = false;
            p->returns = 0;
        } else if (s::free_slot(actor) && p->returns < 3 && ours()) {
            again("interrupted, sent again");
        } else {
            release("released");
        }
        break;
    case Post::State::holding: {
        // `since` is when he was last seen at his place.
        if (d::near_xy(at, p->goal, policy::away_metres * w.length)) {
            p->since = w.now;
            p->idle = 0;
        } else {
            if (log::enabled(log::Level::verbose) && w.now - p->logged > w.duration(.3f)) {
                p->logged = w.now;
                note("away");
            }
            // No order of the player's took him away (that ends the post at once): the mod's or the
            // game's own behaviour did, like a medic gone to a wounded man. That work is left alone to
            // its end (the medic's smoke, his wait for it, the treatment, his own way back); only a man
            // who is then still away and idle is sent back.
            // `idle`: since when he has been away with nothing to do.
            if (on_errand && on_errand(actor)) {
                p->since = w.now;
                p->idle = 0;
            } else if (!s::free_slot(actor) || !ours()) {
                p->idle = 0;
                if (w.now - p->since > w.duration(policy::away_most)) release("left the position");
            } else if (!p->idle) {
                p->idle = w.now;
            } else if (w.now - p->idle > w.duration(policy::away_seconds)) {
                // Something keeps taking him away: after fetch_most walks back he is let go.
                if (p->fetched++ < policy::fetch_most)
                    again("away and idle, back to his place");
                else
                    release("left the position");
            }
            break;
        }
        if (log::enabled(log::Level::verbose) && w.now - p->logged > w.duration(5.f)) {
            p->logged = w.now;
            note("holding");
        }
        if (p->needs_hold && s::free_slot(actor) && ours()) { // he was busy when he arrived
            if (mode() == 0) set_mode(1);
            p->needs_hold = false;
        }
        if (react_armour) watch();
        // Quiet at his place for a while: time to improve it. One try a man; the game decides whether he
        // can (his breed's list or the tool, and the price).
        if (!p->built && (dig_foxholes || raise_tent) && s::live_runtime(w) && !p->ducked &&
            w.now - p->settled > w.duration(build::dig_after) && s::free_slot(actor) && ours()) {
            s::Vec3 centre{};
            float nearest = 0;
            if (!d::recent(d::impacts, w, p->goal, policy::shell_watch * L, policy::shell_quiet, centre, nearest) &&
                !d::recent(d::armour, w, p->goal, policy::armour_far * L, policy::armour_quiet, centre, nearest)) {
                p->built = true;
                const auto begin = [&](const char* name, s::Vec3 where, const char* what) {
                    const Address action = build::action(name);
                    if (!action || !build::may(action, actor) || !build::has_tool(action, actor) ||
                        !build::start(action, actor, where, policy::outward(p->threat, where, -2.f * L, where)))
                        return false;
                    note(what);
                    p->state = Post::State::building;
                    p->since = w.now;
                    return true;
                };
                // The tent: behind the middle of the position, clear of every man's place.
                if (raise_tent && !(d::tent_made && d::near_xy(d::tent_for, p->centre, L)) && role_of &&
                    role_of(actor) == policy::Role::medic) {
                    // Rows behind the centre, the middle of each first.
                    const s::Vec3 back = policy::outward(p->threat, p->centre, 1.f, p->centre);
                    const float bx = back.x - p->centre.x, by = back.y - p->centre.y;
                    bool begun = false;
                    for (unsigned i = 0; i < 9 && !begun; ++i) {
                        const float deep = build::tent_back * (1.f + i / 3 * .5f) * L;
                        const float side = (i % 3 == 0 ? 0.f : i % 3 == 1 ? 1.f : -1.f) * build::tent_clear * L;
                        const s::Vec3 where{p->centre.x + bx * deep - by * side, p->centre.y + by * deep + bx * side,
                                            p->centre.z};
                        bool clear = true;
                        for (unsigned k = 0; k < d::post_count; ++k)
                            clear = clear && !d::near_xy(d::posts[k].goal, where, build::tent_clear * L);
                        begun = clear && begin("medic_rally", where, "putting up the medic tent");
                    }
                    if (begun) {
                        d::tent_made = true;
                        d::tent_for = p->centre;
                        break;
                    }
                    note("no medic tent: no tent kit, or no room behind the middle");
                }
                if (dig_foxholes && !p->in_cover && begin("foxhole", p->goal, "digging in")) break;
            }
        }
        policy::Senses sense{};
        s::Vec3 centre{}, tank{};
        float nearest = 0;
        if (react_shells)
            sense.shells = d::recent(d::impacts, w, p->goal, policy::shell_watch * L, policy::duck_seconds, centre, nearest);
        sense.down = p->ducked != 0;
        sense.armour_close = react_armour && armour_seen && armour_seen(w, actor, policy::armour_close * L, tank);
        sense.fights_armour = p->fights_armour || (fights_armour && fights_armour(actor));
        sense.shielded = p->in_cover && policy::same_side(p->goal, tank, p->threat);
        sense.beside_loss = react_losses && d::lost_near(p->goal);
        auto act = policy::decide(sense);
        // No cover from the armour within reach: down where he is, and the next thing he would do.
        if (act == policy::Act::break_sight &&
            !take_refuge(policy::Refuge::armour, tank, policy::armour_back, "armour close, getting out of sight")) {
            if (!p->prone && go_prone && s::live_runtime(w) && ours() && s::free_slot(actor)) {
                p->prone = true;
                go_prone(actor);
                note("armour close, no cover from it: down"); // and he stays down, like any man in the open
            }
            sense.armour_close = false;
            act = policy::decide(sense);
        }
        switch (act) {
        case policy::Act::stay:
        case policy::Act::break_sight: break;
        case policy::Act::hit_deck:
            if (!go_prone || !s::live_runtime(w) || !ours()) break;
            p->ducked = w.now;
            go_prone(actor);
            ++stat_ducks;
            note("shells near, hitting the deck");
            break;
        case policy::Act::get_up:
            if (s::live_runtime(w) && !ours()) break; // a man knocked down by a blast stays down
            p->ducked = 0;
            // A man in the open stays on his belly; behind cover he comes up to fire over it.
            if (p->in_cover && crouch && s::live_runtime(w)) crouch(actor);
            note("shelling over");
            break;
        case policy::Act::ask_squad: {
            const bool looked = p->looked && w.now - p->looked < w.duration(policy::shift_seconds);
            if (!policy::may_shift(true, looked, d::someone_shifting(), s::free_slot(actor) && ours())) break;
            p->looked = w.now;
            // Take cover against the enemy he is fighting now, if he has one.
            if (const auto target = d::engaged_subject(actor, read<Address>(actor, 0xdc8))) {
                const auto seen = read<std::array<float, 2>>(target, 0x28);
                if (std::isfinite(seen[0]) && std::isfinite(seen[1]) && (seen[0] != 0.f || seen[1] != 0.f))
                    p->threat = {seen[0], seen[1], p->threat.z};
            }
            s::Vec3 found{};
            if ((p->cover_job = d::find_cover(w, actor, p, cover_reach, found))) {
                s::attach(actor, p->cover_job);
                p->goal = found;
                p->in_cover = true;
                p->shifting = true;
                ++stat_shifts;
                walking("shifting away from a lost position");
            } else {
                note("beside a lost position, no better place");
            }
            break;
        }
        }
        break;
    }
    case Post::State::building: {
        // `since`: when he was given the work. The game's order walks him there, does the work and
        // ends; shells, armour and his own fight are the game's to weigh while it runs.
        if (w.now - p->since < w.duration(2.f)) break;
        // While he works the game holds him (not ours to order) even where his order slot reads free.
        const bool busy = !s::free_slot(actor) || !ours();
        // On one of the mod's own errands (a medic gone to the wounded), or busy for longer than any
        // building takes: a member like any other again, under the rules for a man away from his place.
        if ((on_errand && on_errand(actor)) || (busy && w.now - p->since > w.duration(build::build_most))) {
            note("building over, busy elsewhere");
            p->state = Post::State::holding;
            p->since = w.now;
            p->idle = 0;
            break;
        }
        if (busy) break;
        // Done, or it came to nothing: his place again, and the cover that may now be there.
        s::Vec3 found{};
        if (!p->in_cover && d::near_xy(at, p->spot, 3.f * L) && (p->cover_job = d::find_cover(w, actor, p, 2.5f, found))) {
            if (mode() == 1) set_mode(0), p->lifted = true;
            s::attach(actor, p->cover_job);
            p->goal = found;
            p->in_cover = true;
            walking("work done, taking the cover at his place");
        } else {
            again("work done, back to his place");
            p->returns = 0;
        }
        break;
    }
    case Post::State::sheltering: {
        // `since`: when he was last seen at his refuge. `quiet`: when the danger was last noticed.
        if (d::near_xy(at, p->goal, policy::away_metres * L)) {
            p->since = w.now;
        } else {
            if (w.now - p->since > w.duration(policy::away_seconds)) release("left the refuge");
            break;
        }
        watch();
        s::Vec3 centre{};
        float nearest = 0;
        const bool shells = p->refuge == policy::Refuge::shells;
        // Still dangerous back at his place? Asked of the last few seconds only: the quiet time itself
        // is counted below, once.
        if (shells ? d::recent(d::impacts, w, p->spot, policy::shell_watch * L, policy::danger_fresh, centre, nearest) != 0
                   : d::recent(d::armour, w, p->spot, policy::armour_far * L, policy::danger_fresh, centre, nearest) != 0)
            p->quiet = w.now;
        // Shells following him here: on again, but not at every bang.
        if (w.now - p->looked > w.duration(6.f) && flee()) {
            p->looked = w.now;
            break;
        }
        if (w.now - p->quiet > w.duration(shells ? policy::shell_quiet : policy::armour_quiet) && s::free_slot(actor) &&
            ours()) {
            if (s::live_runtime(w) && mode() == 1) set_mode(0);
            note("quiet again, returning to his place");
            p->refuge = policy::Refuge::none;
            p->state = Post::State::pending;
            p->returns = 0;
            p->since = w.now;
        }
        break;
    }
    }
}
} // namespace goh::defend_position
