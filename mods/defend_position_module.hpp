#pragma once

#include "ai_support_26734796.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cmath>
#include <mutex>

// Fortify position (in the code: defend position): the selected men hold the ground they stand on.
// The companion file mod (filemod/) adds a plain button, the action "defend_position"; the host hooks
// the game's handler for such a press and hands the action and the selected men to `pressed`. The
// middle of the men is the centre of an area sized by headcount, and the defence faces the way the
// men are facing (all round if they face every way). Pressed again for men who are all defending
// already, it ends their defence.
// The men get staggered spots filling the area, by role (machine gun on the axis, anti-tank on a flank,
// submachine guns forward, sniper back, medic in the middle). Each man takes cover
// near his spot if there is any, or lies down, and is put on the game's Hold Position mode. From then on
// he is a member of a standing defence: his place is remembered, but he is not held to it (the mod's
// other infantry behaviour, the game and the player's orders all apply, and a man who leaves is let go).
// Where a member is lost, the men beside that place look for better cover, one at a time.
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

// The name of the button's action (filemod/src/defend_position.set: the file's name).
inline constexpr char action_name[] = "defend_position";
inline std::atomic<unsigned> stat_presses{};
// The enemy a man is engaging, checked to be a sighting he still holds (the slot can hold a stale one).
inline Address (*engaged)(Address actor, Address brain) = nullptr;

namespace detail {
inline Address scene{};
inline Tick last_time{};
inline Address engaged_subject(Address actor, Address brain) {
    return !brain ? 0 : engaged ? engaged(actor, brain) : read<Address>(brain, 0x3b8);
}
} // namespace detail

// ---- The men walk to posts spread over the area to hold.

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
// The area to hold: `room` square metres a man, never less than `area_least` metres across the middle.
inline constexpr float room = 265.f; // men in the open about 15 m apart
inline constexpr float area_least = 5.f;
inline float area_radius(unsigned men, float metre) {
    return std::max(area_least, std::sqrt(static_cast<float>(men) * room / (turn / 2))) * metre;
}
// The way the men face, as one direction: the sum of their unit headings. Men facing every way have no
// front (the sum is shorter than `agree` of its greatest length): an all-round defence, {}.
inline constexpr float agree = .35f;
inline Vec3 common_facing(const Vec3* headings, unsigned n) {
    float x = 0, y = 0;
    for (unsigned i = 0; i < n; ++i) x += headings[i].x, y += headings[i].y;
    const float len = std::hypot(x, y);
    return n && len >= agree * static_cast<float>(n) ? Vec3{x / len, y / len, 0} : Vec3{};
}
// The squad's front, in this order: towards the enemy its side knows of nearby (`enemy`: the unit
// directions to them, summed by `common_facing`, so enemies on every side give none); the front of a
// defence already standing beside it (`neighbour`: squads side by side hold one line); the way its
// leader faces (the player's to set, and one man's heading does not follow the last walk as the
// average does); the way the men face. All-round, {}, only when none of these gives a direction.
inline constexpr float front_enemy_metres = 150.f;  // how near a known enemy sets the front
inline constexpr float front_enemy_seconds = 30.f;  // seen now or this recently
inline constexpr float neighbour_metres = 40.f;     // a defence this near the area's edge is "beside it"
inline Vec3 front(const Vec3* headings, unsigned n, const Vec3* leader, const Vec3* enemy = nullptr,
                  unsigned enemies = 0, const Vec3* neighbour = nullptr) {
    if (const Vec3 to = common_facing(enemy, enemies); to.x != 0.f || to.y != 0.f) return to;
    if (neighbour && (neighbour->x != 0.f || neighbour->y != 0.f)) return *neighbour;
    return leader ? *leader : common_facing(headings, n);
}
// With a defence beside it, a squad's machine gun goes to its own outer flank, so the two guns stand
// at the ends of the shared line and fire across its front. `outer`: how far a spot lies to the side
// away from the neighbour (in the area's reach; negative towards him; 0 with no neighbour).
inline constexpr float outer_worth = 2.f; // against `side`, which alone keeps the gun on the axis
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
    float worth = -1.f; // what a man sees over it (`view_worth`); < 0: not rated
    Vec3 through{};     // unit vector out of the cover on the enemy's side, square to its edge; 0: not known
};
// Cover a man fires over or through (4 a window or a firing slot: sandbags offer those too; 5 sandbags
// and fences; 8 a low obstacle he lies behind; 9/10 bushes; 11/12 a bush or a fold in the ground he
// lies behind) is rated by the view from just beyond it: `cover_view_ahead` metres out of the cover,
// square to its edge (`Place::through`; a wall may stand at any angle to the squad's front). Corners
// and hiding places are not rated: the building they belong to would stand in such a ray.
constexpr bool rated_kind(int kind) { return kind == 4 || kind == 5 || (kind >= 8 && kind <= 12); }
inline constexpr float cover_view_ahead = 2.5f;
struct Planned {
    Vec3 at;
    bool cover;
    float worth = -1.f; // of a cover place: the place's own. `plan` rates no spot in the open: the caller does
};
inline constexpr float gap = 2.f, lane = 2.f; // metres
// Men in the open: 15 m from every other man, in cover or not (one shell, one man; each may dig a
// foxhole there; owner 2026-12-08: fan out wider). Rows are staggered, so 13 m between rows keeps the 15 m. Men in cover: 5 m from one
// another, so a wall holds a man every few places, not the whole squad shoulder to shoulder.
inline constexpr float open_gap = 15.f, cover_gap = 5.f, behind = 13.f, abreast = 15.f;
// EXPERIMENT: the shape of the men in the open. 0 the spread (the default), 1 a zigzag line, 2 a straight line.
inline constexpr int open_shape = 0;
// EXPERIMENT: the spread squashed front to back, same ground a man (1 = round; .4 = 0.63 as deep, 1.58 as
// wide): the rear men are in rifle range sooner (owner: "not all rifles will be in range").
inline constexpr float depth_share = 1.f;
inline constexpr float shape_gap = 8.f, shape_zig = 4.f; // metres along the line, and back for every second man
inline constexpr float close_rows = .2f; // the closest spacing, as a share of that: 3 m
inline constexpr unsigned fine = 6; // spots of the even spread tried for a man in the open, per man
// An upstairs window counts from this height above the ground under it (the ground floor's are the
// cover search's), and when it looks towards the enemy: within 60 degrees (`window_arc`, a cosine).
inline constexpr float upstairs_from = 2.5f, window_arc = .5f;
inline constexpr float reach_most = 20.f; // how far from the centre the plan may look for cover, in metres
inline constexpr float vantage_most = 40.f; // and for ground that sees, when the area has too little of it
// What a spot sees: rays from a crouching man's eyes there to a standing man's chest at each of
// `view_ranges` (metres out) along each of `view_fan` (radians off the way to the enemy). A man in the
// open must see `view_enough` of the first three ranges straight ahead. A spot's worth as a vantage
// point is the sum of the ranges it sees to over the whole fan, in units of the first: a crest or a
// forward slope sees further and wider than a hollow (`view_worth`; `view_best` is the most).
inline constexpr float view_ranges[]{40.f, 80.f, 120.f, 200.f};
inline constexpr float view_fan[]{0.f, -.5f, .5f};
inline constexpr float view_eye = .9f, view_mark = 1.f;
inline constexpr unsigned view_enough = 2;
// `clear`: bit (fan * 4 + range) set for a ray that is clear. The sum over all clear rays.
constexpr unsigned view_sum(unsigned clear) {
    unsigned worth = 0;
    for (unsigned f = 0; f < std::size(view_fan); ++f)
        for (unsigned r = 0; r < std::size(view_ranges); ++r)
            if (clear >> (f * std::size(view_ranges) + r) & 1) worth += static_cast<unsigned>(view_ranges[r] / view_ranges[0]);
    return worth;
}
// A spot in the open: 0 when it fails the must-see rule.
constexpr unsigned view_worth(unsigned clear) {
    unsigned ahead = 0;
    for (unsigned r = 0; r < 3; ++r) ahead += clear >> r & 1;
    return ahead < view_enough ? 0 : view_sum(clear);
}
// The same for a cover place, from just beyond it. Cover is given up less lightly than a spot in the
// open: it is blind (0) only when nothing straight ahead is seen, at any range.
constexpr unsigned cover_view(unsigned clear) { return clear & 0xf ? view_sum(clear) : 0; }
static_assert(std::size(view_ranges) == 4 && std::size(view_fan) == 3); // the masks below and in the tests
inline constexpr unsigned view_best = view_worth(0xfff);
// A plain even spread is kept only when its worst spot is worth this share of the best spot around.
inline constexpr float view_share = .75f;
// `cover_within`: cover may be taken this far from the centre (the plan looks further out
// for it when the area holds too little); the men in the open always lie inside `radius`.
// `sees(at)`: what a man in the open at `at` sees towards the enemy: 0 (or false) when not enough,
// else the spot's worth as a vantage point (`view_worth`; true counts as 1). Spots that see are
// preferred, down to three quarters of the spacing, and among them the men take the best first;
// a cover place is not asked (its object stands in the way by design).
// `core`: see `fill` below; 0 = the whole area.
// `others`: the places of men of other defences on this ground. They are kept clear of like places of
// this plan: no shared cover, and the spacing in the open holds between squads too.
// `held`: the first so many of `out` are given, the places of men who are in cover already and stay
// there. The rest of the `n` are planned around them, as around any man in cover.
template <class Sees>
inline void plan(Vec3 centre, float radius, Vec3 facing, const Place* places, unsigned count, unsigned n,
                 float metre, Planned* out, float cover_within, Sees sees, unsigned held = 0, float core = 0.f,
                 const Vec3* others = nullptr, unsigned other_count = 0) {
    cover_within = std::max(radius, cover_within);
    core = core > 0 ? std::min(core, radius) : radius;
    const auto clear = [&](Vec3 at, unsigned made) {
        for (unsigned i = 0; i < made; ++i)
            if (std::hypot(out[i].at.x - at.x, out[i].at.y - at.y) < cover_gap * metre) return false;
        for (unsigned i = 0; i < other_count; ++i)
            if (std::hypot(others[i].x - at.x, others[i].y - at.y) < cover_gap * metre) return false;
        return true;
    };
    // For a spot in the open: `apart` from every man placed so far.
    const auto roomy = [&](Vec3 at, unsigned made, float apart) {
        for (unsigned i = 0; i < made; ++i)
            if (std::hypot(out[i].at.x - at.x, out[i].at.y - at.y) < apart * metre) return false;
        for (unsigned i = 0; i < other_count; ++i)
            if (std::hypot(others[i].x - at.x, others[i].y - at.y) < apart * metre) return false;
        return true;
    };
    const Vec3 across{-facing.y, facing.x, 0};
    const auto forward = [&](Vec3 at) { return (at.x - centre.x) * facing.x + (at.y - centre.y) * facing.y; };
    const auto sideways = [&](Vec3 at) { return (at.x - centre.x) * across.x + (at.y - centre.y) * across.y; };
    const auto from_centre = [&](Vec3 at) { return std::hypot(at.x - centre.x, at.y - centre.y); };
    unsigned made = std::min(held, n);
    float line = 0; // the foremost cover in use inside the area
    bool lined = false;
    for (unsigned i = 0; i < made; ++i)
        if (out[i].cover && from_centre(out[i].at) <= radius)
            line = lined ? std::max(line, forward(out[i].at)) : forward(out[i].at), lined = true;
    const auto open_place = [&](const Place& p) {
        return p.usable && from_centre(p.at) <= cover_within && clear(p.at, made);
    };
    while (made < n) {
        // The nearest free place. One rated for its view is passed over while another is free that is
        // not rated or sees well: worth `view_share` of the best rated one. A blind place (worth 0) is
        // not taken here at all: see `blind_cover` below.
        const auto free = [&](const Place& p) { return p.worth != 0 && open_place(p); };
        float top = 0; // the best rated place that is free (one not rated has -1)
        for (unsigned i = 0; i < count; ++i)
            if (free(places[i])) top = std::max(top, places[i].worth);
        const Place* best = nullptr;
        const Place* poor = nullptr;
        for (unsigned i = 0; i < count; ++i) {
            if (!free(places[i])) continue;
            const float worth = places[i].worth;
            const Place*& pick = worth > 0 && worth < top * view_share ? poor : best;
            if (!pick || from_centre(places[i].at) < from_centre(pick->at)) pick = &places[i];
        }
        if (!best) best = poor;
        if (!best) break;
        if (from_centre(best->at) <= radius) line = lined ? std::max(line, forward(best->at)) : forward(best->at), lined = true;
        out[made++] = {{best->at.x, best->at.y, centre.z}, true, best->worth};
    }
    const auto worth = [&](Vec3 at) { return static_cast<float>(sees(at)); };
    const auto area_spot = [&](Vec3 c, float r, unsigned i, unsigned m) {
        const Vec3 at = policy::area_spot(c, r, i, m);
        if (depth_share == 1.f || (facing.x == 0.f && facing.y == 0.f)) return at;
        const float k = std::sqrt(depth_share);
        const float f = (at.x - c.x) * facing.x + (at.y - c.y) * facing.y, sd = (at.y - c.y) * facing.x - (at.x - c.x) * facing.y;
        return Vec3{c.x + facing.x * f * k - facing.y * sd / k, c.y + facing.y * f * k + facing.x * sd / k, at.z};
    };
    // EXPERIMENT (owner 2026-12-08: staggered stays the default; other shapes are tried against it): the
    // men without cover on one line across the front through the middle, straight or zigzag.
    if (open_shape != 0 && (facing.x != 0.f || facing.y != 0.f)) {
        const unsigned m = n - made;
        for (unsigned k = 0; k < m; ++k) {
            const float side = (static_cast<float>(k) - static_cast<float>(m - 1) / 2) * shape_gap * metre;
            const float back = open_shape == 1 && k % 2 ? -shape_zig * metre : 0.f;
            out[made++] = {{centre.x + facing.x * back - facing.y * side, centre.y + facing.y * back + facing.x * side,
                            centre.z},
                           false};
        }
        return;
    }
    if (!made && core >= radius && !other_count) { // no cover: the even spread as it is, if every man sees from his spot about as well
        float least = 0, most = 0; // as from the best spot there is
        for (unsigned i = 0; i < n; ++i) {
            out[i] = {area_spot(centre, radius, i, n), false};
            const float here = worth(out[i].at);
            least = i ? std::min(least, here) : here;
        }
        for (unsigned i = 0; least > 0 && i < fine * n; ++i) most = std::max(most, worth(area_spot(centre, radius, i, fine * n)));
        if (least > 0 && least >= most * view_share) return;
    }
    // Nobody is placed outside the area: it is the squad's ground. And nobody in front of a man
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
    // nobody's line of fire. Only an area too small for that brings the men closer together. Spots a man
    // can see from come first: every man on one at the full spacing or at three quarters of it; failing
    // that, as many as there are, and the rest of the men wherever there is room.
    // `core`: the area the men stand in, when `radius` has been grown to find ground that sees. A spot
    // inside it is taken while it is worth `view_share` of the best there is: nobody walks to the rim
    // for a little more.
    const auto fill = [&](float tight, bool seeing) {
        const float apart = open_gap * tight;
        // The spots a man may get, in the order they are taken when views do not count: the rows behind
        // the cover line, then the fine even spread.
        struct Spot {
            Vec3 at;
            float worth; // < 0: not asked yet
        };
        std::array<Spot, 64 + fine * 32> spots;
        unsigned total = 0;
        const float squash = std::sqrt(depth_share); // the rows' ground: as much shallower as it is wider
        const unsigned per_row = std::max(1u, static_cast<unsigned>(2 * radius / squash / (abreast * tight * metre)));
        for (unsigned row = 0; rows && total < 64; ++row) {
            const float back = line - (open_gap + behind * static_cast<float>(row)) * tight * metre;
            if (back < -radius * squash) break;
            for (unsigned k = 0; k < per_row && total < 64; ++k) {
                const float side =
                    (static_cast<float>(k) - static_cast<float>(per_row - 1) / 2 + (row % 2 ? .5f : 0.f)) * abreast *
                    tight * metre;
                const Vec3 at{centre.x + facing.x * back + across.x * side,
                              centre.y + facing.y * back + across.y * side, centre.z};
                if (std::hypot(back / squash, side * squash) <= radius && !masks(at)) spots[total++] = {at, -1.f};
            }
        }
        const unsigned row_spots = total;
        for (unsigned i = 0; i < fine * n && total < spots.size(); ++i)
            if (const Vec3 at = area_spot(centre, radius, i, fine * n); !front || !masks(at)) spots[total++] = {at, -1.f};
        for (const bool ahead : {false, true}) // behind the cover line before in front of it
            while (made < n) { // the free spot that sees best; of equals the earlier one
                const Spot* best = nullptr;
                const Spot* inner = nullptr;
                for (unsigned i = ahead ? row_spots : 0; i < total; ++i) {
                    Spot& spot = spots[i];
                    if ((!ahead && rows && i >= row_spots && forward(spot.at) > line) || !roomy(spot.at, made, apart))
                        continue;
                    if (!seeing) {
                        best = &spot;
                        break;
                    }
                    if (spot.worth < 0) spot.worth = worth(spot.at);
                    if (spot.worth <= 0) continue;
                    if (!best || spot.worth > best->worth) best = &spot;
                    if (std::hypot(spot.at.x - centre.x, spot.at.y - centre.y) <= core &&
                        (!inner || spot.worth > inner->worth))
                        inner = &spot;
                }
                if (!best) break;
                if (inner && inner->worth >= best->worth * view_share) best = inner;
                out[made++] = {best->at, false};
            }
    };
    // Cover a man sees nothing from is worth having only where the open ground sees nothing either: it
    // is taken after every spot that sees, and before a man lies blind in the open. Nearest first.
    const auto blind_cover = [&] {
        while (made < n) {
            const Place* best = nullptr;
            for (unsigned i = 0; i < count; ++i)
                if (places[i].worth == 0 && open_place(places[i]) &&
                    (!best || from_centre(places[i].at) < from_centre(best->at)))
                    best = &places[i];
            if (!best) break;
            out[made++] = {{best->at.x, best->at.y, centre.z}, true, 0.f};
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
        blind_cover();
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
inline float suits(Role role, bool facing, float forward, float side, float out, bool in_cover = false,
                   float outer = 0.f) {
    if (role == Role::rifle) return 0.f;
    const float cover = in_cover ? cover_worth : 0.f;
    if (!facing) return cover + (role == Role::medic || role == Role::sniper ? -out : out);
    switch (role) {
        case Role::medic: return cover - out - .5f * std::max(forward, 0.f); // the middle, never the front: every man is near
        case Role::sniper: return cover - forward + .25f * side; // back from the front, off to a side: the long view
        case Role::mg: return cover + .5f * forward - side + outer_worth * outer; // on the axis, a little forward: the widest arc
        case Role::at: return cover + side - .25f * std::fabs(forward); // a flank: the side shot
        default: return cover + forward;                          // submachine gun: closest to the enemy
    }
}
// A man in cover keeps it when the defence begins. Not the medic in cover forward of the middle: his
// place is where every man is near, never the front (`keeps_cover`; he picks again with the rest).
// Who leaves his place for half a minute to dig a foxhole for a man the game does not let dig: the
// men whose weapon the position misses least.
constexpr bool digs_for_others(Role role) { return role == Role::rifle || role == Role::smg; }
constexpr bool keeps_cover(Role role, bool facing, float forward) {
    return !(role == Role::medic && facing && forward > 0);
}
// The weapons the position depends on for what they can see.
constexpr bool needs_view(Role role) { return role == Role::mg || role == Role::at || role == Role::sniper; }
// Nor does one of those keep cover he sees little over (`own`, as `Place::worth`; < 0: not rated, he
// stays): he takes a spot worth `move_gain` times that, if the plan has one and it is about as good
// as a spot gets (`view_share` of `view_best`: a crest, a forward slope). Cover is not left for less.
inline constexpr float move_gain = 2.f;
constexpr bool worth_moving(Role role, float own, float other) {
    return needs_view(role) && own >= 0 && other >= view_best * view_share && other >= own * move_gain;
}
// To those three, cover that sees nothing is no cover at all when the positions are shared out. Nor
// is cover forward of the middle (`forward` > 0, with a front) cover to the medic: see `keeps_cover`.
constexpr bool counts_as_cover(Role role, bool cover, float worth, bool facing = false, float forward = 0) {
    return cover && !(worth == 0 && needs_view(role)) && keeps_cover(role, facing, forward);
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
// Cover a lost man held is taken over by a man lying in the open (in a foxhole too: the front comes
// first), so the position keeps its front: a place lost at least loss_seconds and at most refill_most
// ago, while no man of the defence is engaging an enemy, and under the same care as a shift (one man
// at a time, no second look for shift_seconds).
inline constexpr float refill_most = 600.f;
// No man is sent to a lost man's place while an enemy is known within this of it (metres).
inline constexpr float gap_clear = 30.f;
// How often a man's weapon is looked at again (seconds).
inline constexpr float role_seconds = 3.f;
// (Who may have which place is asked per place: `takes_place`.)
constexpr bool may_refill(bool fighting, bool looked_recently, bool another_moving, bool orderable) {
    return !fighting && !looked_recently && !another_moving && orderable;
}
// A fallen man's weapon. The original mod already lets an idle regular rifleman take a loaded machine
// gun or anti-tank weapon that lies within 16 m of him, and his ammunition (its scavenge module), and
// walks him back to where he stood. So the defence only brings a rifleman to the fallen man's place,
// cover or open, under the same care as a refill; there he is in reach of the weapon and that place
// is his from then on. A rifleman in the open goes before one in cover.
constexpr bool key_weapon(Role role) { return role == Role::mg || role == Role::at; }
constexpr bool may_take_over(bool rifleman, bool in_open, bool rifleman_in_open) {
    return rifleman && (in_open || !rifleman_in_open);
}
// May this man have this lost place? A key man's place is the rifleman's who takes over the weapon;
// with no rifleman left to do that, and for every other lost place, cover goes to a man in the open.
constexpr bool takes_place(bool key, bool cover, bool takes_over, bool in_open, bool rifleman_left) {
    return key && rifleman_left ? takes_over : cover && in_open;
}
// A man seen without his key weapon is still its man for this long (seconds): he may be getting up
// from a wound, with the weapon at his feet.
inline constexpr float role_lower_seconds = 30.f;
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

// A window on an upper floor: a seat of one of a house's wall pieces (a house is boarded like a
// vehicle). `at`: where a man stands in it.
struct Window {
    s::Identity piece{};
    unsigned seat{};
    s::Vec3 at{};
};
struct Post {
    enum class State : Byte { pending, moving, holding, sheltering, building };
    s::Identity man{};
    s::Vec3 spot{};  // his place in the area
    s::Vec3 centre{}; // the area's centre and radius: his cover must lie in or just outside it
    float radius{};
    s::Vec3 threat{}; // where the enemy is, or is expected: he takes cover against this point
    s::Vec3 front{};  // the squad's facing at the press (unit; zero all-round): what he builds faces this way
    s::Vec3 goal{};  // where he is sent: cover near the spot, else the spot
    s::OrderRef order{};
    Tick since{};
    State state{};
    Byte returns{};
    bool cover{};      // his place is a cover place of the plan
    policy::Role role{}; // by his weapon, as last seen on his feet (an anti-tank man stays when armour comes)
    Tick role_seen{};    // when it was last looked at
    Tick role_lower{};   // since when he is seen with a lesser weapon than `role`; 0 = he is not
    bool took_over{};    // he was brought to a fallen man's place for the weapon: he moves up no more
    bool in_cover{};   // he was sent with the game's own cover order
    Tick logged{};     // verbose log only: when his whereabouts were last written
    s::Vec3 danger{};  // in a refuge: where the armour was that he hid from
    bool prone{};     // the defence put him prone
    bool held_before{}; // he was on Hold Position when the defence began: he is left on it when it ends
    bool lifted{};    // the defence took him off Hold Position for the walk to his place (a man posted in the open)
    bool commanded{}; // the player gave him a command since the defence began
    bool stood_down{}; // the player switched the defence off for him
    bool stays{};      // he was in cover when the defence began and has not been looked at yet: he is left as he is
    bool was_cover{}; // for `stays` and `kept`: the place he had when the defence began is cover
    bool kept{};       // he was in cover when the defence began and is sent to a better spot: he stays if he cannot go
    bool needs_hold{}; // he arrived busy: Hold Position is still to be set, once, when he is idle
    bool shifting{}; // this walk takes him away from a place where a man was lost
    Tick looked{};   // when he last looked for a better place; 0 = never
    Tick no_refuge{}; // when a search for cover from armour last found nothing; 0 = never
    policy::Refuge refuge{}; // why he left his place for a refuge, while he is going to or in one
    Tick quiet{};            // sheltering: when the danger was last noticed
    Tick idle{};             // holding, away from his place: since when with nothing to do; 0 = not
    Byte fetched{};          // how often he was sent back to his place from such an absence
    Tick ducked{};           // when he hit the deck for shells falling near; 0 = he is not down for shells
    bool upstairs{};     // he is to take `window`; cleared when that did not work: his spot then
    bool aloft{};        // his place is a window upstairs (sent there, or kept there): no ground place is his
    Window window{};
    Address cover_job{}; // the game's own order while he walks to cover or into a house; compared, never read
    Tick settled{};      // when he got to his place
    bool built{};        // he has had his one try at digging in or putting up the tent
    bool undug{};        // in the open, and the game would not let him dig (no shovel): a neighbour digs for him
    Tick hole_ready{};   // when a neighbour finished digging at his place: he takes that cover
    Tick dug_for{};      // when a neighbour began digging for him (no second one meanwhile)
    Byte helps{};        // how often one began (two at most)
    bool digs_for{};     // he is digging at another man's place, `dig_at`
    s::Vec3 dig_at{};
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
// Set by the host module: the free windows on upper floors within `within` metres of `centre`, on the
// side of their house that faces along `facing` (no facing: any side); how many (at most `max`).
inline unsigned (*windows)(const s::World&, s::Vec3 centre, float within, s::Vec3 facing, Window* out,
                           unsigned max) = nullptr;
// The game's own order that takes a man to that window, ready to attach; 0 when it is no longer free.
inline Address (*window_order)(const s::World&, const Window&) = nullptr;
// Who garrisons the upper floors, in the order they choose: the weapons that gain most from the view
// first, then the riflemen. The submachine gunners and the medic stay on the ground: the doors and
// the approaches, and every man within reach.
inline constexpr policy::Role garrison[]{policy::Role::mg, policy::Role::sniper, policy::Role::at, policy::Role::rifle};
inline constexpr unsigned windows_most = 32; // as many are looked at; a house has a dozen or two
// Seated in something (a house's window, also a vehicle): the reason no module may order him.
inline bool seated(Address actor) { return (read<unsigned>(actor, 0x1C0) >> 28) & 1; }
// Set by the host module: from a crouching man's eyes at `at`, which rays of policy::view_fan x
// view_ranges about `dir` (unit) are clear of ground, buildings and vehicles: one bit each, as
// policy::view_worth reads them. Unset: all of them.
inline unsigned (*view)(const s::World&, Address actor, s::Vec3 at, s::Vec3 dir) = nullptr;
// Set by the host module: is this man at a cover place the plan itself would use (same test as the
// survey: it screens him from the threat, and is no bare hiding place outdoors), within `within`
// metres of it? `place` is that place then (the nearest). Such a man keeps his place when the
// defence begins: the player may have put him there himself, with the game's own drag.
inline bool (*at_cover)(const s::World&, Address actor, s::Vec3 centre, s::Vec3 threat, bool all_round,
                        float within, policy::Place& place) = nullptr;
inline constexpr float stays_within = 1.2f;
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
inline bool dig_foxholes{}, raise_tent{}, engineer_works{};
// How far from his spot a man may take cover, and how far out the enemy is assumed to be, in metres.
inline constexpr float cover_reach = 15.f, threat_range = 60.f;
// Set by the host module: puts a man on his belly. Used for a man who found no cover: nobody stays standing.
inline void (*go_prone)(Address actor) = nullptr;
inline void (*stand_up)(Address actor) = nullptr; // back on his feet
inline void (*crouch)(Address actor) = nullptr;   // up on one knee, behind his cover

namespace detail {
inline constexpr unsigned max_men = 32;
// Presses of the button, waiting for the game's own thread: the men selected at each.
struct Press {
    std::array<s::Identity, max_men> men{};
    unsigned n{};
};
inline std::array<Press, 4> presses{};
inline std::atomic<unsigned> press_count{}; // written under presses_busy; read bare to skip the lock
inline std::mutex presses_mutex;
// The men who are defending, as actor id + 1 (0 = empty), written once a tick: the button's look is
// decided on the game's interface thread, which must not walk the posts.
inline std::array<std::atomic<unsigned>, 64> lit{};
inline Tick lit_time{};
// A press not yet answered: the look it will give the button for that man (id + 1; 0 = none). The game
// redraws the button right after the press, before the simulation has answered it.
inline std::atomic<unsigned> pressed_for{};
inline std::atomic<bool> pressed_on{};
inline bool is_lit(unsigned id_plus_1) {
    for (const auto& one : lit)
        if (one.load(std::memory_order_relaxed) == id_plus_1) return true;
    return false;
}
inline bool tent_made{};  // a medic tent has been started,
inline s::Vec3 tent_for{}; // for the defence with this centre: it gets no second one
inline std::array<Post, 64> posts{};
inline unsigned post_count{};
inline void publish_lit() {
    for (unsigned i = 0; i < lit.size(); ++i) {
        const Post* p = i < post_count ? &posts[i] : nullptr;
        lit[i].store(p && !p->commanded && !p->stood_down ? p->man.id + 1 : 0, std::memory_order_relaxed);
    }
}
inline Post* post_of(Address actor) {
    for (unsigned i = 0; i < post_count; ++i)
        if (posts[i].man.matches(actor)) return &posts[i];
    return nullptr;
}
inline bool near_xy(s::Vec3 a, s::Vec3 b, float radius) { // posts carry the men's mean height, not the ground's
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) <= radius * radius;
}
inline void drop(Post* p) {
    p->order.abandon();
    *p = posts[--post_count];
    posts[post_count] = {};
}
// The places of a defence that was switched off: a man still at his when the next one begins keeps it
// (and is not asked to dig a second foxhole there). Cover `at_cover` finds again goes by that instead.
struct Left {
    decltype(Post::man) man{};
    s::Vec3 at{};
    Tick when{};
    bool built{}, undug{}, live{};
};
inline std::array<Left, 32> left{};
inline unsigned next_left{};
inline constexpr float left_seconds = 600.f, left_within = 3.f;
inline const Left* left_by(const s::World& w, Address man, s::Vec3 here) {
    for (const auto& l : left)
        if (l.live && l.man.matches(man) && w.now - l.when < w.duration(left_seconds) &&
            near_xy(l.at, here, left_within * w.length))
            return &l;
    return nullptr;
}
// For cover_order: is this place within 1.2 m of another man's goal? `claimant` is the man asking.
inline const Post* claimant{};
inline float claim_radius{};
inline bool taken(s::Vec3 place) {
    for (unsigned i = 0; i < post_count; ++i)
        if (&posts[i] != claimant && !posts[i].aloft && near_xy(posts[i].goal, place, claim_radius)) return true;
    return false;
}
// Places where a holding man was lost.
struct Loss {
    s::Vec3 at{};
    Tick when{};
    bool live{};
    s::Vec3 centre{}; // of his defence
    bool cover{};     // he held a cover place on the ground: one to take over (`may_refill`)
    bool key{};       // he carried a machine gun or an anti-tank weapon (`may_take_over`)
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
// Is a man of the defence around `centre` engaging an enemy?
inline bool fighting(const s::World& w, s::Vec3 centre) {
    for (unsigned i = 0; i < post_count; ++i) {
        if (posts[i].centre.x != centre.x || posts[i].centre.y != centre.y) continue;
        const Address man = s::resolve(w, posts[i].man);
        if (man && engaged_subject(man, read<Address>(man, 0xdc8))) return true;
    }
    return false;
}
// Is there a rifleman of the defence around `centre` who could still take over a weapon (`open_only`:
// one who lies in the open)?
inline bool rifleman_left(s::Vec3 centre, bool open_only) {
    for (unsigned i = 0; i < post_count; ++i)
        if (posts[i].centre.x == centre.x && posts[i].centre.y == centre.y && posts[i].role == policy::Role::rifle &&
            !posts[i].took_over && !posts[i].aloft && !posts[i].commanded && !posts[i].stood_down &&
            !(open_only && posts[i].in_cover))
            return true;
    return false;
}
inline bool someone_shifting() {
    for (unsigned i = 0; i < post_count; ++i)
        if (posts[i].shifting) return true;
    return false;
}
// Twice a second: a holding man who died or is gone leaves a loss at his place.
inline Tick last_tally{}, last_sides{};
inline std::array<unsigned, 8> sides_last{};
inline unsigned tally_hostile{}, tally_posts{};
inline void sides(const s::World& w) {
    // The soldiers alive by owner, for the log (the measure of any fight, with or without a defence).
    if (s::live_runtime(w) && log::enabled(log::Level::verbose) && w.now - last_sides > w.duration(5.f)) {
        last_sides = w.now;
        std::array<unsigned, 8> owner{}, alive{};
        unsigned sides = 0;
        s::actors(w, [&](Address a) {
            if (!(read<Byte>(a, 0x30) & 4) || s::dead_human(a)) return;
            unsigned i = 0;
            while (i < sides && owner[i] != s::owner(a)) ++i;
            if (i == sides && sides < owner.size()) owner[sides++] = s::owner(a);
            if (i < sides) ++alive[i];
        });
        if (alive != sides_last) {
            char text[96]{};
            int at = 0;
            for (unsigned i = 0; i < sides && at < 80; ++i) at += std::snprintf(text + at, sizeof text - static_cast<unsigned>(at), " %u=%u", owner[i], alive[i]);
            log::write(log::Level::verbose, "FIGHT soldiers by owner:%s", text);
            sides_last = alive;
        }
    }
}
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
            const bool key = policy::key_weapon(posts[i].role) && !posts[i].aloft; // a window is no place to take over
            losses[next_loss++ % losses.size()] = {posts[i].goal, w.now, true, posts[i].centre,
                                                   posts[i].in_cover && !posts[i].aloft, key};
            ++stat_losses;
            log::write(log::Level::verbose, "DEFEND-LOSS at=(%.0f %.0f)%s", static_cast<double>(posts[i].goal.x),
                       static_cast<double>(posts[i].goal.y), key ? " key weapon" : "");
        }
        drop(&posts[i]);
    }
    // How the fight stands, for the log: the men of the defence, and the enemy soldiers alive in the scene.
    if (post_count && s::live_runtime(w) && w.now - last_tally > w.duration(5.f)) {
        last_tally = w.now;
        const auto mine = s::resolve(w, posts[0].man);
        unsigned hostile = 0;
        if (mine)
            s::actors(w, [&](Address a) {
                if ((read<Byte>(a, 0x30) & 4) && s::owner(a) != s::owner(mine) && !s::dead_human(a)) ++hostile;
            });
        // And how many of the men have an enemy soldier within rifle range (120 m), with the nearest
        // enemy's distance from the nearest man: how much of the defence is in the fight.
        if (hostile && mine) {
            unsigned in_range = 0;
            float front = 1e9f;
            for (unsigned i = 0; i < post_count; ++i) {
                const auto man = s::resolve(w, posts[i].man);
                if (!man) continue;
                float nearest = 1e9f;
                s::actors(w, [&](Address a) {
                    if ((read<Byte>(a, 0x30) & 4) && s::owner(a) != s::owner(mine) && !s::dead_human(a))
                        nearest = std::min(nearest, std::hypot(s::pos(a).x - s::pos(man).x, s::pos(a).y - s::pos(man).y));
                });
                front = std::min(front, nearest);
                if (nearest <= 120.f * w.length) ++in_range;
            }
            log::write(log::Level::verbose, "DEFEND-RANGE nearest=%.0f m in_range=%u of %u", static_cast<double>(front / w.length),
                       in_range, post_count);
        }
        if (hostile != tally_hostile || post_count != tally_posts)
            log::write(log::Level::verbose, "DEFEND-TALLY men=%u enemy_soldiers=%u", post_count, hostile);
        tally_hostile = hostile, tally_posts = post_count;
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
// Gives every one of these men a post: the defence of the ground they stand on.
inline void assign(const s::World& w, const Address* men, unsigned n) {
    unsigned sightings = 0; // for the log: how many of them are engaging an enemy
    for (unsigned i = 0; i < n; ++i) sightings += detail::engaged_subject(men[i], read<Address>(men[i], 0xdc8)) != 0;
    using policy::Role;
    std::array<Role, max_men> roles{};
    std::array<bool, max_men> placed{};
    // The centre: the middle of the men. The front: the way they face.
    s::Vec3 origin{};
    std::array<s::Vec3, max_men> headings{};
    for (unsigned i = 0; i < n; ++i) {
        roles[i] = role_of ? role_of(men[i]) : Role::rifle;
        const auto at = s::pos(men[i]);
        origin = {origin.x + at.x / static_cast<float>(n), origin.y + at.y / static_cast<float>(n),
                  origin.z + at.z / static_cast<float>(n)};
        const auto ahead = read<std::array<float, 2>>(men[i], 0x50); // his own +X axis in the world
        const float len = std::hypot(ahead[0], ahead[1]);
        if (std::isfinite(len) && len > .5f) headings[i] = {ahead[0] / len, ahead[1] / len, 0};
    }
    const float metre = w.length;
    const float radius = policy::area_radius(n, metre);
    // The leader: the man the men's group names, if he is one of them and his heading is known.
    const s::Vec3* leading = nullptr;
    if (s::live_runtime(w) && n)
        if (const Address group = read<Address>(read<Address>(men[0], 0xdc8), 0x100))
            for (unsigned i = 0; i < n; ++i)
                if (men[i] == read<Address>(group, 0xa8) && (headings[i].x != 0.f || headings[i].y != 0.f))
                    leading = &headings[i];
    // The enemy the men's side knows of nearby: the directions to each sighting, from the centre.
    std::array<s::Vec3, 64> hostile{};
    unsigned hostiles = 0;
    if (s::live_runtime(w) && n)
        s::actors(w, [&](Address a) {
            if (!(read<Byte>(a, 0x30) & 4) || !goh::auto_smoke::allies(w.base, s::owner(men[0]), s::owner(a))) return;
            s::hostiles_seen(w, a, policy::front_enemy_seconds, [&](s::Vec3 seen) {
                const float dx = seen.x - origin.x, dy = seen.y - origin.y, len = std::hypot(dx, dy);
                if (hostiles < hostile.size() && len > w.length && len < policy::front_enemy_metres * w.length)
                    hostile[hostiles++] = {dx / len, dy / len, 0};
                return hostiles >= hostile.size();
            });
        });
    // A defence of other men beside this ground: the middle of its places and its front.
    s::Vec3 beside{}, beside_front{};
    unsigned beside_count = 0;
    for (unsigned k = 0; k < post_count; ++k) {
        const Post& other = posts[k];
        bool own = other.commanded || other.stood_down ||
                   !near_xy(other.goal, origin, radius + policy::neighbour_metres * metre);
        for (unsigned i = 0; i < n && !own; ++i) own = other.man.matches(men[i]);
        if (own) continue;
        beside.x += other.goal.x, beside.y += other.goal.y, ++beside_count;
        if (other.front.x != 0.f || other.front.y != 0.f) beside_front = other.front;
    }
    if (beside_count) beside.x /= static_cast<float>(beside_count), beside.y /= static_cast<float>(beside_count);
    const s::Vec3 facing = policy::front(headings.data(), n, leading, hostile.data(), hostiles, &beside_front);
    const s::Vec3 to_enemy = policy::common_facing(hostile.data(), hostiles);
    const bool to_foe = to_enemy.x != 0.f || to_enemy.y != 0.f;
    // Which side of this ground (across the front) the neighbour is on: +1, -1, or 0 for none or dead ahead.
    const float beside_side = (beside.x - origin.x) * facing.y - (beside.y - origin.y) * facing.x;
    const float outer_sign = !beside_count || std::fabs(beside_side) < 5.f * metre ? 0.f : beside_side > 0 ? -1.f : 1.f;
    log::write(log::Level::verbose, "DEFEND-FRONT %s (%.2f %.2f) sightings=%u neighbours=%u outer=%.0f",
               to_foe ? "towards the enemy"
               : beside_front.x != 0.f || beside_front.y != 0.f ? "the neighbouring defence's"
               : leading ? "the leader's facing" : "the men's facing",
               static_cast<double>(facing.x), static_cast<double>(facing.y), hostiles, beside_count,
               static_cast<double>(outer_sign));
    const bool has_facing = facing.x != 0.f || facing.y != 0.f;
    const auto towards = [&](s::Vec3 a, s::Vec3 b, s::Vec3 otherwise) {
        const float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot(dx, dy);
        return len > metre ? s::Vec3{dx / len, dy / len, 0} : otherwise;
    };
    const s::Vec3 dir{1.f, 0, 0}; // all-round, for a spot at the very centre
    // All-round, each place has its own threat: straight out from the centre.
    const s::Vec3 threat = policy::along(origin, has_facing ? facing : dir, threat_range * metre);
    // The plan: cover first. It looks further out, step by step, while men are left without cover, and
    // keeps a wider search only when it gives more men cover.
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
        unsigned clear; // the rays that are clear, as `view` gives them
    };
    static std::array<Seen, 4096> seen; // game thread only; three areas of spots and three surveys of cover fit
    unsigned seen_count = 0;
    const auto look = [&](s::Vec3 at) { return has_facing ? facing : towards(origin, at, dir); };
    const auto rays = [&](s::Vec3 at) {
        for (unsigned i = 0; i < seen_count; ++i)
            if (seen[i].at.x == at.x && seen[i].at.y == at.y) return seen[i].clear;
        const unsigned clear = view(w, scout, at, look(at));
        log::write(log::Level::verbose, "DEFEND-VIEW at=(%.0f %.0f) clear=%03x worth=%u of %u, as cover %u",
                   static_cast<double>(at.x), static_cast<double>(at.y), clear, policy::view_worth(clear),
                   policy::view_best, policy::cover_view(clear));
        if (seen_count < seen.size()) seen[seen_count++] = {at, clear};
        return clear;
    };
    const bool looks = view && s::live_runtime(w); // otherwise every spot counts as seeing
    const auto sees = [&](s::Vec3 at) { return looks ? policy::view_worth(rays(at)) : 1u; };
    // The men who are in cover already stay where they are: the plan begins with their places.
    std::array<unsigned, max_men> stays{};
    std::array<const Left*, max_men> was_left{}; // the open place he keeps, as the last defence left it
    unsigned held = 0;
    // What a man sees over (or through) a cover place; -1 for a kind that is not rated. Asked from just
    // beyond the cover; the rays still run towards the enemy.
    const auto rate = [&](const policy::Place& place) {
        if (!policy::rated_kind(place.kind)) return -1.f;
        const bool known = place.through.x != 0.f || place.through.y != 0.f;
        return looks ? static_cast<float>(policy::cover_view(rays(policy::along(
                           place.at, known ? place.through : look(place.at), policy::cover_view_ahead * metre))))
                     : 1.f;
    };
    for (unsigned i = 0; i < n && at_cover && s::live_runtime(w); ++i) {
        policy::Place place{};
        const auto here = s::pos(men[i]);
        // A man in an upstairs window (seated in the house: actor+0x1C0 bit 28, the reason no module
        // may order him) has the best place there is: he keeps it.
        if (s::Vec3 below = here; seated(men[i]) && s::ground(w, below) &&
                                  here.z - below.z >= policy::upstairs_from * metre) {
            wider_plan[held] = {{here.x, here.y, origin.z}, true};
            stays[held++] = i;
            continue;
        }
        if (!policy::keeps_cover(roles[i], has_facing, (here.x - origin.x) * facing.x + (here.y - origin.y) * facing.y))
            continue;
        // (A man still digging is not ours to order, and keeps the place he digs at all the same.)
        if (s::autonomous(men[i], false) && at_cover(w, men[i], origin, threat, !has_facing, stays_within, place))
            wider_plan[held] = {place.at, true, rate(place)}; // the place, not where he stands beside it
        else if (const auto* was = left_by(w, men[i], here)) // his open place of the defence before this one
            wider_plan[held] = {was->at, false}, was_left[i] = was;
        else
            continue;
        stays[held++] = i;
    }
    // The plan for the area itself first. Then twice more, looking further out: for cover (to
    // `reach_most`), and, while men in the open would see nothing from their spots, for ground that
    // sees (the area itself grows, to `vantage_most`: a crest or a forward slope nearby). A wider plan
    // is taken when it leaves fewer men blind, or as many and more of them in cover.
    unsigned found = 0, covered = 0, blind = 0;
    float reach = radius;
    // The places of the men of other defences (not these men's own posts, which are planned anew).
    static std::array<s::Vec3, 128> others; // game thread only
    unsigned other_count = 0;
    for (unsigned k = 0; k < post_count; ++k) {
        const Post& other = posts[k];
        // Only men near enough to matter, at their places (a man in a refuge: his place, not the refuge;
        // not a man upstairs, who takes no ground).
        const s::Vec3 at = other.state == Post::State::sheltering ? other.spot : other.goal;
        bool own = other.commanded || other.stood_down || other.aloft ||
                   !near_xy(at, origin, radius + policy::vantage_most * metre);
        for (unsigned i = 0; i < n && !own; ++i) own = other.man.matches(men[i]);
        if (!own && other_count < others.size()) others[other_count++] = at;
    }
    // And every other soldier of the player's side or an ally's who stands on this ground with nothing
    // to do, fortified or not: where he is counts as taken, so nobody is sent on top of him or into
    // the cover he lies at. Not a man with an order (he is on his way somewhere), not a man mounted or
    // in a house (he takes no ground), and not a man whose post above already stands for him.
    const unsigned posted = other_count;
    if (s::live_runtime(w) && n)
        s::actors(w, [&](Address a) {
            if (other_count >= others.size() || !s::on_feet(a) || seated(a) || !s::free_slot(a) ||
                !goh::auto_smoke::allies(w.base, s::owner(men[0]), s::owner(a)))
                return;
            const s::Vec3 at = s::pos(a);
            if (!near_xy(at, origin, radius + policy::vantage_most * metre)) return;
            for (unsigned i = 0; i < n; ++i)
                if (a == men[i]) return;
            if (const Post* his = post_of(a); his && !his->commanded && !his->stood_down) return;
            others[other_count++] = at;
        });
    log::write(log::Level::verbose, "DEFEND-OTHERS posts=%u friends=%u", posted, other_count - posted);
    for (const float wider : {1.f, 1.5f, 2.f}) {
        const float out = std::min(radius * wider, std::max(radius, policy::reach_most * metre));
        const float area = wider > 1.f && blind ? std::min(radius * wider, std::max(radius, policy::vantage_most * metre))
                                                : radius;
        const unsigned seen_places = survey && s::live_runtime(w)
                                  ? survey(w, scout, origin, threat, !has_facing, out / metre, places.data(),
                                           static_cast<unsigned>(places.size()))
                                  : 0;
        for (unsigned i = 0; held < n && i < seen_places; ++i) places[i].worth = rate(places[i]);
        policy::plan(origin, area, facing, places.data(), seen_places, n, metre, wider_plan.data(), out, sees, held,
                     radius, others.data(), other_count);
        unsigned in_cover = 0, unseeing = 0;
        for (unsigned i = 0; i < n; ++i) { // a spot in the open gets its worth here: every spot has one from now on
            if (!wider_plan[i].cover) wider_plan[i].worth = static_cast<float>(sees(wider_plan[i].at));
            in_cover += wider_plan[i].cover;
            // In the open or behind cover. Not a man who keeps the cover he has: no plan changes that.
            unseeing += i >= held && wider_plan[i].worth == 0;
        }
        if (wider == 1.f || unseeing < blind || (unseeing == blind && in_cover > covered))
            planned = wider_plan, reach = std::max(out, area), found = seen_places, covered = in_cover, blind = unseeing;
        if (covered == n || (!blind && (!survey || out >= policy::reach_most * metre))) break;
    }
    unsigned covers = 0;
    const auto post_at = [&](unsigned man, unsigned spot) {
        placed[man] = used[spot] = true;
        // The movement mode the player had him on (1 = Hold Position). In a defence already, the mode
        // is the defence's own: what he had before that one counts.
        bool held_before = s::live_runtime(w) && ((read<unsigned>(read<Address>(men[man], 0xdc8), 0x398) >> 12) & 3) == 1;
        if (auto* old = post_of(men[man])) {
            held_before = old->held_before;
            if (old->prone && stand_up && s::live_runtime(w) && s::autonomous(men[man], false)) stand_up(men[man]);
            drop(old);
        }
        if (post_count == posts.size()) return;
        Post& post = posts[post_count++];
        post = {};
        post.held_before = held_before;
        post.man = s::identity(men[man]);
        post.spot = post.goal = planned[spot].at;
        post.cover = planned[spot].cover;
        post.centre = origin;
        post.radius = reach;
        post.threat = has_facing ? threat : policy::outward(origin, post.spot, threat_range * metre, threat);
        post.front = facing;
        post.role = roles[man];
        post.since = w.now;
        covers += post.cover;
        ++stat_posts;
        static constexpr const char* names[]{"rifle", "smg", "mg", "at", "sniper", "medic"};
        log::write(log::Level::verbose, "DEFEND-ROLE man=%u %s %s spot=(%.0f %.0f)",
                   read<unsigned>(men[man], 0xC0), names[static_cast<unsigned>(roles[man])],
                   post.cover ? "cover" : "open", static_cast<double>(post.spot.x), static_cast<double>(post.spot.y));
    };
    // Those in cover already: their own places, and no order. But see policy::worth_moving: such a man
    // takes the free spot that sees best, and his cover is left for another.
    // The free spot that sees best, if a man of this role gives up cover worth `own` for it; else n.
    const auto vantage = [&](Role role, float own) {
        unsigned better = n;
        float most = 0;
        for (unsigned k = held; k < n; ++k) // never another kept man's place
            if (!used[k] && planned[k].worth > most && policy::worth_moving(role, own, planned[k].worth))
                better = k, most = planned[k].worth;
        return better;
    };
    // Upstairs windows near the squad's ground that look towards the enemy: the longest view there
    // is, so in a town the squad garrisons the houses (`garrison`). The sniper takes the highest
    // window, the others the nearest. Such a man keeps a spot of the plan (one nobody took) for when
    // the window fails.
    static std::array<Window, windows_most> wins; // game thread only
    std::array<unsigned, max_men> window_of{}; // 1 + index into `wins`; 0 = none
    std::array<bool, windows_most> window_taken{};
    const unsigned win_count = windows && s::live_runtime(w)
                                   ? windows(w, origin, policy::reach_most, has_facing ? facing : s::Vec3{},
                                             wins.data(), static_cast<unsigned>(wins.size()))
                                   : 0;
    for (const Role role : garrison)
        for (unsigned k = 0; k < n && win_count; ++k) {
            // Only a man who can take the order now: one the game's cover order still holds keeps his cover.
            if (roles[k] != role || placed[k] || !s::autonomous(men[k], false) || !s::free_slot(men[k])) continue;
            unsigned best = win_count;
            float best_cost = 0;
            for (unsigned i = 0; i < win_count; ++i) {
                const float cost = role == Role::sniper ? -wins[i].at.z : auto_smoke::distance2(s::pos(men[k]), wins[i].at);
                if (!window_taken[i] && (best == win_count || cost < best_cost)) best = i, best_cost = cost;
            }
            if (best == win_count) break;
            window_taken[best] = placed[k] = true;
            window_of[k] = best + 1;
        }
    unsigned moved = 0;
    for (const Role role : policy::by_claim) // the best spot to the weapon that claims first
        for (unsigned i = 0; i < held; ++i) {
            if (roles[stays[i]] != role || placed[stays[i]]) continue;
            const unsigned better = vantage(role, planned[i].worth);
            if (better == n) continue;
            post_at(stays[i], better);
            if (auto* p = post_of(men[stays[i]])) p->kept = true, p->was_cover = planned[i].cover;
            ++moved;
        }
    for (unsigned i = 0; i < held; ++i) {
        if (placed[stays[i]]) continue;
        post_at(stays[i], i);
        if (auto* p = post_of(men[stays[i]])) {
            p->stays = true;
            p->was_cover = planned[i].cover;
            if (const Left* was = was_left[stays[i]]) {
                p->built = was->built, p->undug = was->undug;
                if (p->built && !p->undug) p->hole_ready = w.now; // the foxhole he dug there, if it is done
            }
        }
    }
    // The specialists pick first, each the free position that suits him best.
    for (const Role role : policy::by_claim)
        for (unsigned k = 0; k < n; ++k) {
            if (roles[k] != role || placed[k]) continue;
            unsigned best = n;
            float best_score = 0;
            for (unsigned i = 0; i < n; ++i) {
                if (used[i]) continue;
                const float dx = (planned[i].at.x - origin.x) / reach, dy = (planned[i].at.y - origin.y) / reach;
                const float ahead = dx * facing.x + dy * facing.y;
                const float score = policy::suits(role, has_facing, ahead, std::fabs(dx * facing.y - dy * facing.x),
                                                  std::hypot(dx, dy),
                                                  policy::counts_as_cover(role, planned[i].cover, planned[i].worth,
                                                                          has_facing, ahead),
                                                  outer_sign * (dx * facing.y - dy * facing.x));
                if (best == n || score > best_score) best = i, best_score = score;
            }
            // The same choice as for a man kept in cover: not behind cover he sees little over.
            if (best != n && planned[best].cover)
                if (const unsigned better = vantage(role, planned[best].worth); better != n) best = better;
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
    for (unsigned k = 0; k < n; ++k) { // the men for the windows: a spot nobody took, and the window
        if (!window_of[k]) continue;
        unsigned spot = 0;
        while (spot < n - 1 && used[spot]) ++spot; // as many spots are left as there are such men
        post_at(k, spot);
        if (auto* p = post_of(men[k])) {
            p->upstairs = true;
            p->window = wins[window_of[k] - 1];
            log::write(log::Level::verbose, "DEFEND-WINDOW man=%u window=(%.0f %.0f %.0f) seat=%u",
                       read<unsigned>(men[k], 0xC0), static_cast<double>(p->window.at.x),
                       static_cast<double>(p->window.at.y), static_cast<double>(p->window.at.z), p->window.seat);
        }
    }
    log::write(log::Level::verbose,
               "DEFEND-ASSIGN %s men=%u radius=%.1f metre=%.2f centre=(%.0f %.0f) facing=(%.2f %.2f) "
               "threat=(%.0f %.0f) places=%u cover=%u open=%u enemy_seen_by=%u spots_looked=%u blind=%u stayed=%u moved=%u",
               has_facing ? "fronted" : "all-round", n, static_cast<double>(reach), static_cast<double>(metre),
               static_cast<double>(origin.x), static_cast<double>(origin.y), static_cast<double>(facing.x),
               static_cast<double>(facing.y), static_cast<double>(threat.x), static_cast<double>(threat.y), found,
               covers, n - covers, sightings, seen_count, blind, held - moved, moved);
}
// The button was pressed for these men. More than half of them defending: their defence ends. Otherwise
// they all start one, together, where they stand (a man who was in another defence leaves it).
inline void toggle(const s::World& w, const Press& press) {
    const unsigned local = s::live_runtime(w) ? read<Byte>(w.base, runtime::table().glob.local_player) : 0u;
    std::array<Address, max_men> men{};
    unsigned n = 0, defending = 0;
    const auto add = [&](Address a) {
        men[n++] = a;
        const auto* p = post_of(a);
        defending += p && !p->commanded && !p->stood_down;
    };
    for (unsigned i = 0; i < press.n; ++i)
        if (const Address a = s::resolve(w, press.men[i]);
            a && s::user_human(a) && (!s::live_runtime(w) || s::owner(a) == local))
            add(a);
    // The game hands over one man of a selection of several (measured: sixteen selected, one in the
    // vector): it merges the selected men into one group (brain+0x100, at most twelve, also when they
    // come from several squads) and lists its leader. As the game's own squad actions do (0xB90C40), a
    // lone leader stands for his group: the others are the player's soldiers in it. A lone man who
    // leads nobody is just himself.
    if (n == 1 && s::live_runtime(w))
        if (const Address group = read<Address>(read<Address>(men[0], 0xdc8), 0x100);
            group && read<Address>(group, 0xa8) == men[0]) {
            const Address first = men[0];
            s::actors(w, [&](Address a) {
                const Address brain = a != first ? s::user_human(a) : 0;
                if (brain && read<Address>(brain, 0x100) == group && s::owner(a) == local && n < men.size()) add(a);
            });
        }
    if (!n) {
        log::write(log::Level::verbose, "DEFEND-ASSIGN nobody selected");
        return;
    }
    // Most of them are defending: the press ends it. (Not "all": one of them may be down, or have
    // been sent off with an order of his own since, and the press must still end it for the rest.)
    if (defending * 2 > n) {
        for (unsigned i = 0; i < n; ++i)
            if (auto* p = post_of(men[i])) p->stood_down = true;
        log::write(log::Level::verbose, "DEFEND-END men=%u", n);
        return;
    }
    assign(w, men.data(), n);
}
} // namespace detail

inline void reset() {
    detail::scene = 0;
    detail::last_time = 0;
    for (unsigned i = 0; i < detail::post_count; ++i) detail::posts[i].order.abandon();
    detail::posts = {};
    detail::post_count = 0;
    detail::impacts = {};
    detail::armour = {};
    detail::next_impact = detail::next_armour = 0;
    detail::losses = {};
    detail::left = {};
    detail::next_left = 0;
    detail::next_loss = 0;
    detail::last_sweep = detail::last_listen = 0;
    detail::tent_made = false;
    {
        std::lock_guard<std::mutex> lock(detail::presses_mutex);
        detail::press_count = 0;
    }
    stat_presses = 0;
    for (auto& id : detail::lit) id = 0;
    detail::pressed_for = 0;
    detail::lit_time = 0;
}
// For the button's look (host: tactical_infantry::button_update, on the interface thread). `selected`:
// the actor the game lists as selected, or 0. -1: not our button. 1: he is defending, the button shows
// pressed in. 0: it does not.
inline int button_lit(Address action, Address selected) {
    if (!action || s::native_string(action + 0x440) != action_name) return -1;
    if (!selected) return 0;
    const unsigned id = read<unsigned>(selected, 0xC0) + 1;
    if (!id) return 0;
    if (detail::pressed_for.load() == id) return detail::pressed_on.load();
    return detail::is_lit(id);
}
// The game's handler for a press of a plain action button (hooked by the host: tactical_infantry::
// pressed), on whatever thread the game runs it. `selection`: the game's vector of the selected actors.
// True when the action is ours: the press is kept for the game's own thread, and the host then puts
// the button back as the game does after an action that has run.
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
            // The look until the press is answered: the opposite of the first man's now. Set before the
            // press can be taken, under the lock that take_presses clears it under.
            const unsigned id = press.men[0].id + 1;
            d::pressed_on = !d::is_lit(id);
            d::pressed_for = id;
            d::presses[k] = press, d::press_count = k + 1;
        }
    }
    ++stat_presses;
    return true;
}
// A new scene, or time running backwards (a reload): every defence is forgotten. Then the presses
// that have come in are answered.
inline void take_presses(const s::World& w) {
    namespace d = detail;
    const auto current = s::entity_scene(w);
    if (current != d::scene || w.now < d::last_time) {
        reset();
        d::scene = current;
    }
    d::last_time = w.now;
    if (w.now != d::lit_time) {
        d::lit_time = w.now;
        d::publish_lit();
    }
    if (!current || !d::press_count.load(std::memory_order_relaxed)) return; // every actor, every tick: cheap
    std::array<d::Press, 4> taken;
    unsigned count = 0;
    {
        std::lock_guard<std::mutex> lock(d::presses_mutex);
        count = d::press_count;
        for (unsigned i = 0; i < count; ++i) taken[i] = d::presses[i];
        d::press_count = 0;
    }
    for (unsigned i = 0; i < count; ++i) {
        // Single-player only: on a multiplayer host the press may be another player's.
        if (runtime::is_host_emit(s::base)) {
            log::write(log::Level::summary, "Fortify position: ignored, it works in single-player only");
            continue;
        }
        d::toggle(w, taken[i]);
    }
    d::publish_lit();
    {
        std::lock_guard<std::mutex> lock(d::presses_mutex);
        if (!d::press_count) d::pressed_for = 0; // a press that came in meanwhile keeps its look
    }
}
// Call from the serial actor callback, for every actor.
// For the game's idle regroup (see tactical_infantry::follower): a man holding a post, or sheltering
// from it, is not walked back to his squad leader. Game thread only, like tick.
inline bool keeps_place(Address actor) {
    const auto* p = detail::post_of(actor);
    return p && (p->state == Post::State::holding || p->state == Post::State::sheltering || p->state == Post::State::building) &&
           !p->commanded && !p->stood_down;
}
// A command of the player's reached the man (tactical_infantry::commanded): his post ends at his next
// tick, and from this moment he follows his squad again.
inline void on_command(Address actor) {
    namespace d = detail;
    if (auto* p = d::post_of(actor)) p->commanded = true;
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
    take_presses(w);
    d::sides(w);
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
        // A search for cover from armour that found nothing is not repeated at once (a tank may stay for minutes).
        if (armour && p->no_refuge && w.now - p->no_refuge < w.duration(3.f)) return false;
        // From armour: only to cover that shields from it, close by. Otherwise `distance` away.
        const s::Vec3 target = armour ? at : policy::refuge(at, danger, p->threat, distance * L);
        s::Vec3 found{};
        d::claimant = p;
        d::claim_radius = 1.2f * L;
        const Address job = cover_order && s::live_runtime(w)
                                ? cover_order(w, actor, target, danger, armour ? policy::armour_reach : policy::refuge_reach,
                                              d::taken, found, armour)
                                : 0;
        if (!job && armour) {
            p->no_refuge = w.now;
            return false;
        }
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
        if (react_armour && p->role != policy::Role::at && armour_seen && armour_seen(w, actor, policy::armour_close * L, tank) &&
            !(p->refuge == policy::Refuge::armour && policy::same_side(at, tank, p->danger)))
            return take_refuge(policy::Refuge::armour, tank, policy::armour_back, "armour close, getting out of sight");
        return false;
    };
    // On his belly by the defence's doing: laid down at his place, for shells, or in a refuge.
    const auto down = [&] { return p->prone || p->ducked || p->state == Post::State::sheltering; };
    // Switched off: he is his squad's again, on his feet and off the Hold Position the defence gave him
    // (a man the player had on Hold Position before stays on it, where he is now).
    if (p->stood_down) {
        if (s::live_runtime(w) && ours()) {
            if (down() && stand_up) stand_up(actor);
            if (mode() == 1 && !p->held_before) set_mode(0);
        }
        p->lifted = false;
        // His place is remembered for the next defence (in cover too: where `at_cover` does not find
        // it again, a foxhole for one).
        if ((p->state == Post::State::holding || p->state == Post::State::building) && !p->aloft) {
            for (auto& l : d::left) // one place for a man: the newest
                if (l.live && l.man.id == p->man.id && l.man.ptr == p->man.ptr) l.live = false;
            d::left[d::next_left++ % d::left.size()] = {p->man, p->state == Post::State::holding ? p->goal : p->spot,
                                                        w.now, p->built, p->undug, true};
        }
        release("released: the defence was switched off");
        return;
    }
    // The player's order comes first.
    if (p->commanded) {
        // He goes as he would have without the defence: on his feet, not crawling.
        if (down() && stand_up && s::live_runtime(w) && ours()) stand_up(actor);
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
        if (p->stays) {
            // In cover already: no walk, no other cover looked for. He is in position as he is. Once:
            // a later return to his place is the ordinary walk to it.
            p->stays = false;
            p->goal = at;
            p->aloft = seated(actor);
            p->in_cover = p->was_cover; // or the open place he had in the defence before this one
            p->cover_job = 0;
            note(p->was_cover ? "stays in his cover" : "stays at his place");
            p->state = Post::State::moving; // with no order: taken as arrived at the next look
            p->since = w.now;
            break;
        }
        if (s::free_slot(actor) && ours()) {
            // A man already on Hold Position (an earlier defence) would walk back to where it was set.
            if (s::live_runtime(w) && mode() == 1) set_mode(0), p->lifted = true;
            // Cover near his spot, if there is any; the open spot itself otherwise.
            p->goal = p->spot;
            s::Vec3 found{};
            p->in_cover = false;
            // A window upstairs: the game's own order into the house (as the player's right-click on a
            // window gives it). One try; after that his spot in the plan.
            const bool up = std::exchange(p->upstairs, false) && !p->returns && window_order;
            if (up && (p->cover_job = window_order(w, p->window))) {
                s::attach(actor, p->cover_job);
                p->goal = {p->window.at.x, p->window.at.y, at.z};
                p->aloft = true;
                p->in_cover = true;
                walking("sent to an upstairs window");
            } else if (p->cover && (p->cover_job = d::find_cover(w, actor, p, 1.5f, found))) {
                // His place in the plan is a cover place: the game's own order for the place right there.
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
        } else if (p->kept && !p->returns && w.now - p->since > w.duration(3.f)) {
            // He was in cover and cannot be sent to the better spot (the game's cover order may still
            // hold him): he keeps the cover he has, as a member of the defence.
            p->kept = false;
            p->stays = true;
        } else if (on_errand && on_errand(actor)) {
            // On one of the mod's own errands (the medic at a wounded man), when the defence began or
            // on his way: he is sent to his place when that is done.
            p->since = w.now;
        } else if (w.now - p->since > w.duration(15.f)) {
            // Still busy with something else (not the player's order: that ends the post at once).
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
        if (p->aloft && !seated(actor)) {
            // The order into the house ended and he is not in the window (under it, perhaps): his spot.
            p->aloft = false;
            if (p->returns < 3)
                again("did not get to the window, to his spot");
            else
                release("released");
        } else if (const bool stuck = p->returns >= 3 && s::free_slot(actor) && !(on_errand && on_errand(actor)) &&
                                      d::near_xy(at, p->goal, 15.f * w.length);
                   stuck || d::near_xy(at, p->goal, 3.f * w.length)) {
            // Three walks that ended short of a place close by (seen in a wood: a cover place 3.5 m off
            // that no walk got him to): where he stands is his place, in the open.
            if (stuck) p->goal = at, p->in_cover = false, note("cannot get to his cover: takes the place he stands on");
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
        } else if (on_errand && on_errand(actor)) {
            // One of the mod's own errands took him on the way (the medic to a wounded man): he is a
            // member all the same, away from his place. The rules for that send him there afterwards.
            note("on an errand before he got to his place");
            p->shifting = false; // or nobody else of the defence would move while he is away
            p->needs_hold = true;
            p->state = Post::State::holding;
            p->since = p->settled = w.now;
        } else if (p->returns < 3) {
            // Cut short: by the game's own doing (it turns a man to face an enemy he has seen, measured:
            // 3 of 7 men on their way when an attack began), not the player's. Sent again when he is free.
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
        // Time to build: settled for a while, free, and not in a fight (nobody of this defence has an
        // enemy he is engaging, no shells or armour lately, no man lost here).
        const auto calm = [&] {
            s::Vec3 centre{};
            float nearest = 0;
            return s::live_runtime(w) && !p->ducked && w.now - p->settled > w.duration(build::dig_after) &&
                   s::free_slot(actor) && ours() &&
                   !d::recent(d::impacts, w, p->goal, policy::shell_watch * L, policy::shell_quiet, centre, nearest) &&
                   !d::recent(d::armour, w, p->goal, policy::armour_far * L, policy::armour_quiet, centre, nearest) &&
                   !d::lost_near(p->goal) && !d::fighting(w, p->centre);
        };
        const auto begin = [&](const char* name, s::Vec3 where, const char* what) {
            const Address action = build::action(name);
            // Every work of a squad with a front faces the same way: along the front, not at one point
            // ahead (men far out on a wide line would turn their works in towards it).
            const bool fronted = p->front.x != 0.f || p->front.y != 0.f;
            const s::Vec3 towards = fronted ? policy::along(where, p->front, 2.f * L)
                                            : policy::outward(p->centre, where, 2.f * L,
                                                              policy::outward(p->threat, where, -2.f * L, where));
            if (!action || !build::may(action, actor) || !build::has_tool(action, actor) ||
                !build::start(action, actor, where, towards))
                return false;
            note(what);
            p->state = Post::State::building;
            p->since = w.now;
            return true;
        };
        // A neighbour has dug at his place: into it.
        // (Asked for some seconds: the digger may still be standing in it.)
        if (p->hole_ready && p->in_cover) p->hole_ready = 0;
        if (p->hole_ready && !(s::free_slot(actor) && ours())) {
            p->hole_ready = w.now; // still at work on it himself: the seconds count from when he is free
        } else if (p->hole_ready && s::live_runtime(w)) {
            s::Vec3 found{};
            if ((p->cover_job = d::find_cover(w, actor, p, 2.5f, found))) {
                if (p->prone && stand_up) stand_up(actor);
                p->prone = false;
                if (mode() == 1) set_mode(0), p->lifted = true;
                s::attach(actor, p->cover_job);
                p->goal = found;
                p->in_cover = true;
                p->undug = false;
                p->hole_ready = 0;
                walking("taking the foxhole dug for him");
                break;
            }
            if (w.now - p->hole_ready > w.duration(10.f)) p->hole_ready = 0;
        }
        if (!p->built && (dig_foxholes || raise_tent)) {
            if (calm()) {
                p->built = true;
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
                        p->undug = dig_foxholes && !p->in_cover; // no foxhole of his own: a neighbour digs it
                        break;
                    }
                    note("no medic tent: no tent kit, or no room behind the middle");
                }
                if (dig_foxholes && !p->in_cover) {
                    // An engineer digs the game's bigger trench (`foxhole_big`: 90 s, cost 20).
                    if (engineer_works && begin("foxhole_big", p->goal, "digging a trench")) break;
                    if (begin("foxhole", p->goal, "digging in")) break;
                    p->undug = true; // the game's rule (no shovel, not his to build): see below
                    note("cannot dig in himself");
                }
            }
        } else if (dig_foxholes && !p->undug && !p->aloft && role_of && policy::digs_for_others(role_of(actor))) {
            // A man the game would not let dig (the sniper, the medic: no shovel) gets his foxhole from
            // a neighbour who can: the nearest such man of this defence, one digger for each at a time
            // (so several are dug at once), two tries for each.
            Post* needy = nullptr;
            for (unsigned i = 0; i < d::post_count; ++i) {
                Post& other = d::posts[i];
                if (other.undug && !other.in_cover && !other.aloft && other.state == Post::State::holding &&
                    other.helps < 2 && !other.hole_ready &&
                    !(other.dug_for && w.now - other.dug_for < w.duration(build::build_most)) &&
                    other.centre.x == p->centre.x && other.centre.y == p->centre.y &&
                    (!needy || auto_smoke::distance2(at, other.spot) < auto_smoke::distance2(at, needy->spot)))
                    needy = &other;
            }
            // Only a man the game lets dig (the squad leader has no shovel either).
            const Address foxhole = needy && calm() ? build::action("foxhole") : 0;
            if (foxhole && build::may(foxhole, actor) && build::has_tool(foxhole, actor)) {
                const s::Vec3 where = needy->spot;
                ++needy->helps;
                if (begin("foxhole", where, "digging in for a man who cannot")) {
                    needy->dug_for = w.now;
                    p->digs_for = true;
                    p->dig_at = needy->spot;
                    break;
                }
                note("could not dig for a man who cannot");
            }
        }
        policy::Senses sense{};
        s::Vec3 centre{}, tank{};
        float nearest = 0;
        if (react_shells)
            sense.shells = d::recent(d::impacts, w, p->goal, policy::shell_watch * L, policy::duck_seconds, centre, nearest);
        sense.down = p->ducked != 0;
        sense.armour_close = react_armour && armour_seen && armour_seen(w, actor, policy::armour_close * L, tank);
        sense.fights_armour = p->role == policy::Role::at || (fights_armour && fights_armour(actor));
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
        case policy::Act::stay: {
            // Cover a lost man of this defence held, quiet since: one man from the open takes it over.
            if (!react_losses || !s::live_runtime(w)) break;
            // What he carries, looked at every few seconds while he is on his feet: he may have taken
            // up a fallen man's weapon. (A man who is hit drops his, and is still the gunner whose place
            // and weapon are to be taken over: `sweep` reads the role when he is lost.)
            if (role_of && (!p->role_seen || w.now - p->role_seen > w.duration(policy::role_seconds)) &&
                s::on_feet(actor)) {
                p->role_seen = w.now;
                const auto role = role_of(actor);
                // A key weapon in his hands counts at once; its loss only when it has lasted (a man
                // getting up from a wound has his at his feet for a moment).
                const bool lower = policy::key_weapon(p->role) && !policy::key_weapon(role);
                if (role == p->role || !lower) p->role_lower = 0;
                if (lower && !p->role_lower) p->role_lower = w.now;
                if (role != p->role && (!lower || w.now - p->role_lower > w.duration(policy::role_lower_seconds))) {
                    log::write(log::Level::verbose, "DEFEND-WEAPON man=%u role %u -> %u", read<unsigned>(actor, 0xC0),
                               static_cast<unsigned>(p->role), static_cast<unsigned>(role));
                    p->role = role;
                    p->role_lower = 0;
                }
            }
            if (p->took_over) break;
            // A place of this defence, lost long enough ago and not too long: the rare case. With none,
            // nothing more is asked.
            const auto open = [&](const d::Loss& loss) {
                return loss.live && loss.centre.x == p->centre.x && loss.centre.y == p->centre.y &&
                       w.now - loss.when > w.duration(policy::loss_seconds) &&
                       w.now - loss.when < w.duration(policy::refill_most);
            };
            if (std::none_of(d::losses.begin(), d::losses.end(), open)) break;
            // A place a man of the defence holds or is on his way to is no gap (the entry stays, for
            // the case that he does not get there).
            const auto held = [&](s::Vec3 place) {
                for (unsigned i = 0; i < d::post_count; ++i)
                    if (!d::posts[i].aloft && d::near_xy(d::posts[i].goal, place, 1.5f * L)) return true;
                return false;
            };
            // (Not the medic: his place is the middle, never the front.)
            const bool in_open = !p->in_cover && !p->aloft && p->role != policy::Role::medic;
            const bool looked = p->looked && w.now - p->looked < w.duration(policy::shift_seconds);
            if (!policy::may_refill(d::fighting(w, p->centre), looked, d::someone_shifting(),
                                    s::free_slot(actor) && ours()))
                break;
            p->looked = w.now; // whatever comes of it: no second look for shift_seconds
            // A fallen man's machine gun or anti-tank weapon comes first, and is a rifleman's to take.
            const bool takes = !p->aloft && policy::may_take_over(p->role == policy::Role::rifle, in_open,
                                                                 d::rifleman_left(p->centre, true));
            const bool rifleman_left = d::rifleman_left(p->centre, false);
            d::Loss* gap = nullptr;
            bool barred = false; // a place that would be his has the enemy at or close to it
            for (auto& loss : d::losses) {
                if (!open(loss) || !policy::takes_place(loss.key, loss.cover, takes, in_open, rifleman_left) ||
                    held(loss.at) ||
                    (gap && (loss.key < gap->key ||
                             (loss.key == gap->key &&
                              auto_smoke::distance2(at, loss.at) >= auto_smoke::distance2(at, gap->at)))))
                    continue;
                // Not into a place the enemy is at or close to: that gap stays, and is looked at again
                // later; another that is clear may be taken meanwhile.
                if (s::post_overrun(w, actor, loss.at, policy::gap_clear))
                    barred = true;
                else
                    gap = &loss;
            }
            if (!gap) {
                if (barred) note("the lost man's place is not clear of the enemy");
                break;
            }
            const auto rise = [&] { // what every move up begins with; one man at a time
                if (p->prone && stand_up) stand_up(actor);
                p->prone = false;
                p->shifting = true;
                ++stat_shifts;
            };
            // A key man's place with a rifleman to take over the weapon: his place from now on (he moves
            // up no more), the cover there if there is any, the spot itself otherwise; the weapon is the
            // original mod's to hand him. Every other lost place: its cover, or nothing.
            const bool take_over = gap->key && takes;
            const s::Vec3 own = std::exchange(p->spot, gap->at);
            const bool on_hold = mode() == 1; // Hold Position would walk him back
            s::Vec3 found{};
            if (const Address job = gap->cover ? d::find_cover(w, actor, p, 1.5f, found) : 0) {
                rise();
                if (on_hold) set_mode(0), p->lifted = true;
                p->cover_job = job;
                s::attach(actor, job);
                p->goal = found;
                p->cover = p->in_cover = true;
            } else if (take_over) {
                if (on_hold) set_mode(0);
                if (!s::move(actor, gap->at, d::permit, p->order)) {
                    if (on_hold) set_mode(1);
                    p->spot = own; // he stays where he is, and the place is asked for again
                    note("cannot go to the fallen man's place");
                    break;
                }
                rise();
                if (on_hold) p->lifted = true;
                p->cover_job = 0;
                p->goal = gap->at;
                p->cover = p->in_cover = false;
            } else {
                p->spot = own;
                // Gone for good, unless the place is only barred for now (another man lost beside it).
                if (!d::taken_or_lost(gap->at)) gap->live = false;
                note("no cover left where a man was lost");
                break;
            }
            if (take_over) p->took_over = true, gap->live = false; // one try a place
            walking(take_over ? "moving up to a fallen man's place and weapon" : "moving up to the cover a lost man held");
            break;
        }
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
        // Dug for another man: that man looks for the foxhole (if there is none he stays as he is, and
        // a neighbour may try once more). True when this man was such a digger.
        const auto dug = [&] {
            if (!std::exchange(p->digs_for, false)) return false;
            for (unsigned i = 0; i < d::post_count; ++i)
                if (Post& other = d::posts[i]; &other != p && other.undug && !other.in_cover && !other.aloft &&
                                               d::near_xy(other.spot, p->dig_at, L))
                    other.hole_ready = w.now, other.dug_for = 0;
            return true;
        };
        // On one of the mod's own errands (a medic gone to the wounded), or busy for longer than any
        // building takes: a member like any other again, under the rules for a man away from his place.
        if ((on_errand && on_errand(actor)) || (busy && w.now - p->since > w.duration(build::build_most))) {
            note("building over, busy elsewhere");
            dug();
            p->state = Post::State::holding;
            p->since = w.now;
            p->idle = 0;
            break;
        }
        if (busy) break;
        // Done, or it came to nothing: his place again, and the cover that may now be there. A man
        // back from digging for another returns to the cover he had (his own foxhole).
        const bool helped = dug();
        s::Vec3 found{};
        if ((helped ? p->in_cover : !p->in_cover && d::near_xy(at, p->spot, 3.f * L)) &&
            (p->cover_job = d::find_cover(w, actor, p, 2.5f, found))) {
            if (mode() == 1) set_mode(0), p->lifted = true;
            s::attach(actor, p->cover_job);
            p->goal = found;
            p->in_cover = true;
            walking("work done, taking the cover at his place");
        } else {
            // His own work may not offer its places yet (seen: one digger in three found none at this
            // moment): looked for again from his place, for some seconds.
            if (!helped && !p->in_cover) p->hole_ready = w.now ? w.now : 1;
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
