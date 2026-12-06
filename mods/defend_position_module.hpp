#pragma once

#include "actor_coordinator.hpp"
#include "ai_support_26734796.hpp"
#include <algorithm>
#include <array>
#include <cmath>

// Defend position. The companion file mod (filemod/) lets the player place
// two kinds of marker entity: "defend_line" (a line to hold) and "defend_zone" (an all-round position).
// This module finds new markers, reads kind, spot, the direction and length of the placing drag and the
// men who placed it, and sends those men to posts along the line or around the ring. Each man takes cover
// near his spot if there is any and holds until the player orders him elsewhere. Medics stand behind;
// other roles are not told apart yet. The marker's own +X axis points along the drag (the action's
// Rotation -90), so the drag runs along (cos yaw, sin yaw) in the world. A plain click reads yaw -90 and
// scale 1 (within float noise): a 10 m line, or a ring sized by headcount.
// Only the local player's own selected men are ever moved. Build contract:
// research/notes/defend-position-26734796.md.
namespace goh::defend_position {
namespace s = ai_support;
using runtime::Address;
using runtime::Byte;
using runtime::Tick;
using s::read;

enum class Kind { none, line, around };
// Entity names, also each entity's {props} tag (filemod/src/defend_line.def, defend_zone.def).
inline constexpr char line_name[] = "defend_line";
inline constexpr char around_name[] = "defend_zone";
inline Kind kind_of(std::string_view entity_name) {
    return entity_name == line_name ? Kind::line : entity_name == around_name ? Kind::around : Kind::none;
}
inline std::atomic<unsigned> stat_markers_seen{};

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
// Makes room by forgetting markers that are gone. False when every remembered marker is still there:
// further markers are then ignored rather than reported again on every scan.
inline bool remember(Address e) {
    if (known_count == known.size()) {
        unsigned kept = 0;
        for (const auto& k : known)
            if (s::live_entity(k.ptr) && k.matches(k.ptr)) known[kept++] = k;
        known_count = kept;
    }
    if (known_count == known.size()) return false;
    known[known_count++] = s::identity(e);
    return true;
}
inline bool has_prop(Address e) {
    const auto props = s::span(read<Address>(e, 0x548), 0x330);
    return s::tag(props, line_name) || s::tag(props, around_name);
}
// The player's own human soldiers, alive: returns the brain, or 0 for anything else.
inline Address user_human(Address a) {
    if (!(read<Byte>(a, 0x30) & 4) || s::dead_human(a)) return 0;
    const auto brain = read<Address>(a, 0xdc8);
    return brain && read<Address>(brain, 0x38) == a && (read<unsigned>(brain, 0x398) & 3) == 1 ? brain : 0;
}
} // namespace detail

// The drag that placed the marker also scales it (action keyword ScaleFromSize: one unit of scale for
// every drag_metres(kind) of drag). The scale is not in the entity's own transform; it shows in the world
// bounding box of its placement volume, reached through the pointer at +0x5A8 (min at +8, max at +0x14).
// Unturned, that box is a square of box_side * scale + box_margin. Measured in game against markers
// clicked at both ends of five drags: the result was within 0.2 percent each time.
// Returns 1 for an undragged marker, 0 if unreadable.
inline constexpr float box_side = 364.f; // research/tests/test_filemod.py holds the .def files to this
inline constexpr float box_margin = 20.f;
// The ScaleFromSize of each action in filemod/src/fortify.append.set (research/tests/test_filemod.py
// holds the two together). A plain click therefore leaves a 10 m line or a ring of 5 m radius.
inline constexpr float line_metres = 10.f, around_metres = 5.f;
inline constexpr float drag_metres(Kind kind) {
    return kind == Kind::line ? line_metres : around_metres;
}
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

// ---- The placers walk to posts along the line or around the ring.

namespace policy {
using s::Vec3;
inline constexpr float turn = 6.2831853f;
inline Vec3 along(Vec3 from, Vec3 dir, float distance) {
    return {from.x + dir.x * distance, from.y + dir.y * distance, from.z};
}
// Spot i of n, spread evenly along a line of `length` that starts at `start`.
inline Vec3 line_spot(Vec3 start, Vec3 dir, float length, unsigned i, unsigned n) {
    return along(start, dir, length * (static_cast<float>(i) + .5f) / static_cast<float>(n));
}
// Spot i of n on a ring.
inline Vec3 ring_spot(Vec3 centre, float radius, unsigned i, unsigned n) {
    const float a = turn * static_cast<float>(i) / static_cast<float>(n);
    return {centre.x + radius * std::cos(a), centre.y + radius * std::sin(a), centre.z};
}
// A drag sets the radius itself. A click (scale 1) asks for a ring sized by headcount: the ring as
// drawn, or wider when that leaves less than 3 m of perimeter a man.
inline float ring_radius(float scale, unsigned men, float metre) {
    const float drawn = (scale > 0.f ? scale : 1.f) * drag_metres(Kind::around) * metre;
    if (std::fabs(scale - 1.f) > .01f) return drawn;
    return std::max(drawn, static_cast<float>(men) * 3.f * metre / turn);
}
// The line's front: its unit normal on the side away from `from` (where the men are coming from).
inline Vec3 front(Vec3 start, Vec3 dir, float length, Vec3 from) {
    const Vec3 mid = along(start, dir, length / 2);
    const Vec3 n{-dir.y, dir.x, 0};
    return n.x * (mid.x - from.x) + n.y * (mid.y - from.y) < 0 ? Vec3{-n.x, -n.y, 0} : n;
}
} // namespace policy

struct Post {
    enum class State : Byte { pending, moving, holding };
    s::Identity man{};
    s::Vec3 spot{};  // his place on the line or ring
    s::Vec3 threat{}; // where the enemy is, or is expected: he takes cover against this point
    s::Vec3 goal{};  // where he is sent: cover near the spot, else the spot
    s::OrderRef order{};
    Tick since{};
    State state{};
    Byte returns{};
    Address cover_job{}; // the game's own move-to-cover order while he walks to cover; compared, never read
};
inline std::atomic<unsigned> stat_posts{}, stat_moves{};
// Set by the host module: true for a medic. Medics get a post behind the others.
inline bool (*is_medic)(Address) = nullptr;
// Set by the host module: the best free cover within `radius` metres of `spot`, screened from `threat`
// if possible and not `taken`, as a ready MoveToCover order owned by the caller; 0 when there is none.
inline Address (*cover_order)(const s::World&, Address actor, s::Vec3 spot, s::Vec3 threat, float radius,
                              bool (*taken)(s::Vec3), s::Vec3& found) = nullptr;
// How far from his spot a man may take cover, and how far out the enemy is assumed to be, in metres.
inline constexpr float cover_reach = 15.f, threat_range = 60.f;
// A posted man found further than this from his spot has been ordered away by the player (metres).
inline constexpr float leash = 18.f;
// Set by the host module: puts a man on his belly. Used for a man who found no cover: nobody stays standing.
inline void (*go_prone)(Address actor) = nullptr;

namespace detail {
inline constexpr unsigned max_men = 32;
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
// For cover_order: is this place within 2 m of another man's goal? `claimant` is the man asking.
inline const Post* claimant{};
inline float claim_radius{};
inline bool taken(s::Vec3 place) {
    for (unsigned i = 0; i < post_count; ++i)
        if (&posts[i] != claimant && near_xy(posts[i].goal, place, claim_radius)) return true;
    return false;
}
inline Address find_cover(const s::World& w, Address actor, Post* p, float radius, s::Vec3& found) {
    if (!cover_order || !s::live_runtime(w)) return 0;
    claimant = p;
    claim_radius = 2.f * w.length;
    return cover_order(w, actor, p->spot, p->threat, radius, taken, found);
}
inline bool permit(const s::World&, Address actor, Address order) {
    const auto* p = post_of(actor);
    return p && p->order.get() == order;
}
// Gives every placer a post for this marker. The nearest free man takes each spot in turn.
inline void assign(const s::World& w, Address e, Kind kind) {
    for (unsigned i = post_count; i-- > 0;) // free the posts of men who are gone
        if (const auto man = s::resolve(w, posts[i].man); !man || s::dead_human(man)) drop(&posts[i]);
    const Placers by = placers(w);
    const unsigned local = s::live_runtime(w) ? read<Byte>(w.base, runtime::table().glob.local_player) : 0u;
    std::array<Address, max_men> men{};
    unsigned n = 0;
    s::Vec3 sum{}, enemy{};
    unsigned sightings = 0;
    if (by.group_count)
        s::actors(w, [&](Address a) {
            const auto brain = user_human(a);
            if (!brain || !by.has(read<Address>(brain, 0x100)) || n == men.size()) return;
            if (s::live_runtime(w) && s::owner(a) != local) return;
            men[n++] = a;
            const auto p = s::pos(a);
            sum = {sum.x + p.x, sum.y + p.y, 0};
            if (const auto target = read<Address>(brain, 0x3b8)) { // the enemy this man is engaging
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
    const auto fighters_end =
        std::stable_partition(men.begin(), men.begin() + n, [](Address a) { return !(is_medic && is_medic(a)); });
    unsigned fighters = static_cast<unsigned>(fighters_end - men.begin());
    if (!fighters) fighters = n; // medics only: they hold the position themselves

    const auto m = read<std::array<float, 9>>(e, 0x50);
    const float yaw = std::atan2(m[1], m[0]);
    const s::Vec3 origin = s::pos(e), dir{std::cos(yaw), std::sin(yaw), 0};
    const float found = drag_scale(e, yaw), scale = found > 0.f ? found : 1.f, metre = w.length;
    const float reach =
        kind == Kind::line ? scale * drag_metres(kind) * metre : policy::ring_radius(scale, fighters, metre);
    // The front: towards the enemy the men are engaging; with none known, away from where they come from.
    const s::Vec3 mid = kind == Kind::line ? policy::along(origin, dir, reach / 2) : origin;
    s::Vec3 from{sum.x / static_cast<float>(n), sum.y / static_cast<float>(n), 0};
    if (sightings) {
        enemy = {enemy.x / static_cast<float>(sightings), enemy.y / static_cast<float>(sightings), origin.z};
        from = {2 * mid.x - enemy.x, 2 * mid.y - enemy.y, 0}; // "coming from" the far side of the enemy
    }
    const s::Vec3 front = policy::front(origin, dir, reach, from);

    std::array<bool, max_men> used{};
    for (unsigned k = 0; k < n; ++k) {
        s::Vec3 spot;
        unsigned first = 0, last = fighters;
        if (k < fighters) {
            spot = kind == Kind::line ? policy::line_spot(origin, dir, reach, k, fighters)
                                      : policy::ring_spot(origin, reach, k, fighters);
        } else { // medics: behind the middle of the line, or inside the ring
            const float back = static_cast<float>(k - fighters) * 2.f * metre;
            spot = kind == Kind::line ? policy::along(mid, front, -8.f * metre - back)
                                      : policy::along(origin, dir, back);
            first = fighters;
            last = n;
        }
        unsigned best = n;
        float best_d = 0;
        for (unsigned i = first; i < last; ++i) {
            const float d = auto_smoke::distance2(s::pos(men[i]), spot);
            if (!used[i] && (best == n || d < best_d)) best = i, best_d = d;
        }
        if (best == n) continue;
        used[best] = true;
        if (auto* old = post_of(men[best])) drop(old);
        if (post_count == posts.size()) continue;
        s::Vec3 face = front; // on a ring: outwards
        if (kind == Kind::around) {
            const float dx = spot.x - origin.x, dy = spot.y - origin.y, len = std::hypot(dx, dy);
            face = len > 1.f ? s::Vec3{dx / len, dy / len, 0} : dir;
        }
        Post& post = posts[post_count++];
        post = {};
        post.man = s::identity(men[best]);
        post.spot = post.goal = spot;
        post.threat = sightings ? enemy : policy::along(spot, face, threat_range * metre);
        post.since = w.now;
        ++stat_posts;
    }
    log::write(log::Level::verbose,
               "DEFEND-ASSIGN kind=%s men=%u fighters=%u reach=%.1f metre=%.2f posts=%u enemy_seen_by=%u at=(%.0f %.0f)",
               kind == Kind::line ? "line" : "around", n, fighters, static_cast<double>(reach),
               static_cast<double>(metre), post_count, sightings, static_cast<double>(enemy.x),
               static_cast<double>(enemy.y));
}
inline void report(const s::World& w, Address e, Kind kind) {
    const auto m = read<std::array<float, 12>>(e, 0x50); // 3x3 rotation, then the position (+0x74)
    const float yaw = std::atan2(m[1], m[0]);
    const bool live = s::live_runtime(w);
    const Placers by = live ? placers(w) : Placers{};
    const auto exts = s::span(read<Address>(e, 0x578), 0);
    const long long ext_count =
        exts.valid(sizeof(Address), 1024) ? static_cast<long long>((exts.end - exts.first) / sizeof(Address)) : -1;
    const unsigned local_player = live ? read<Byte>(w.base, runtime::table().glob.local_player) : 0u;
    log::write(log::Level::verbose,
               "DEFEND-PROBE marker #%u kind=%s ptr=0x%llx id=%u flags30=0x%02x flags38=0x%x yaw_deg=%.1f "
               "m=[%.3f %.3f %.3f | %.3f %.3f %.3f | %.3f %.3f %.3f] pos=(%.1f %.1f %.1f) "
               "drag_scale=%.3f prop=%d extenders=%lld placer_groups=%u placer_men=%u local_player=%u",
               stat_markers_seen.load(), kind == Kind::line ? "line" : "around",
               static_cast<unsigned long long>(e), read<unsigned>(e, 0xC0),
               static_cast<unsigned>(read<Byte>(e, 0x30)), read<unsigned>(e, 0x38),
               yaw * 57.29578f, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11],
               static_cast<double>(drag_scale(e, yaw)), has_prop(e) ? 1 : 0, ext_count, by.group_count, by.men,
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
    stat_markers_seen = 0;
}
// Finds markers not seen before and passes each, with its kind, to `found`. Scans at most twice a second of game time.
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
        const auto kind = kind_of(s::native_string(e + 0xF0));
        if (kind == Kind::none || d::is_known(e) || !d::remember(e)) return;
        if (!d::primed) return; // there before a load or scene change: an old order, not a new one
        ++stat_markers_seen;
        found(e, kind);
    });
    d::primed = true;
}
// Call from the serial actor callback, for every actor.
inline void tick(const s::World& w, Address actor) {
    namespace d = detail;
    scan(w, [&](Address e, Kind kind) {
        if (log::enabled(log::Level::verbose)) d::report(w, e, kind);
        d::assign(w, e, kind);
    });
    if (!d::post_count) return;
    auto* p = d::post_of(actor);
    if (!p) return;
    const auto note = [&](const char* what) {
        const auto at = s::pos(actor);
        log::write(log::Level::verbose, "DEFEND-POST man=%u %s at=(%.0f %.0f) post=(%.0f %.0f)",
                   read<unsigned>(actor, 0xC0), what, static_cast<double>(at.x), static_cast<double>(at.y),
                   static_cast<double>(p->goal.x), static_cast<double>(p->goal.y));
    };
    const auto walking = [&](const char* what) {
        note(what);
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
        d::drop(p);
    };
    // Direct control, an inhibited or wounded man: is he ours to order at all?
    const auto ours = [&] { return !s::live_runtime(w) || s::autonomous(actor, false); };
    const s::Vec3 at = s::pos(actor);
    // A move order the player gives a selection reaches the men through their squad, not as an order of
    // their own. Measured in game: brain+0x39C bit 13 is set while a man stands, walks to his post or is
    // shuffled by the squad's battle logic, and clear while he follows such a player move. A man who
    // has reached his post once and shows it clear has been ordered away.
    if ((p->state == Post::State::holding || p->returns) && s::live_runtime(w) &&
        !(read<unsigned>(read<Address>(actor, 0xdc8), 0x39c) & (1u << 13))) {
        release("released by a player move");
        return;
    }
    switch (p->state) {
    case Post::State::pending:
        if (s::free_slot(actor) && ours()) {
            // Cover near his spot, if there is any; the open spot itself otherwise.
            p->goal = p->spot;
            s::Vec3 found{};
            if ((p->cover_job = d::find_cover(w, actor, p, cover_reach, found))) {
                // The game's own order: he walks there and takes up the cover's posture and facing.
                s::attach(actor, p->cover_job);
                p->goal = found;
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
        // The walk ended. Near the post: arrived. Elsewhere and idle: something cut it short. Elsewhere
        // under an order: the player gave another one.
        if (d::near_xy(at, p->goal, 3.f * w.length)) {
            const bool open = p->goal.x == p->spot.x && p->goal.y == p->spot.y; // no cover was found
            note(open ? "arrived, prone in the open" : "arrived");
            if (open && go_prone && s::live_runtime(w) && ours()) go_prone(actor);
            p->state = Post::State::holding;
        } else if (s::free_slot(actor) && p->returns < 3 && ours()) {
            again("interrupted, sent again");
        } else {
            release("released");
        }
        break;
    case Post::State::holding: {
        const bool away = !d::near_xy(at, p->goal, 4.f * w.length);
        if (!ours()) {
            if (away) release("released, not ours to order");
            break;
        }
        // The squad's own logic calls a standing man back into formation (the follow flag, brain+0x39C
        // bit 9): keep it cleared while he holds.
        const auto brain = read<Address>(actor, 0xdc8);
        if (read<unsigned>(brain, 0x39c) & (1u << 9)) s::native<void (*)(Address, Byte)>(0x91B360)(brain, 0);
        const bool nearby = d::near_xy(at, p->spot, leash * w.length);
        if (!away) {
            if (w.now - p->since > w.duration(20.f)) p->returns = 0;
        } else if (!s::free_slot(actor)) {
            // He is walking away under an order that is not ours. One of this mod's own errands (a medic
            // going to a casualty, an ammunition run, a grenade dodge) will bring him back or leave him
            // free. The squad's own battle logic also shuffles men a few metres when they are in
            // contact: inside the leash we wait and see where he ends up. Beyond it, it is the player's
            // new order, and ends the post. Measured in game: a group move order from the player sets
            // neither the user-move flag (bit 28) nor a squad waypoint, so distance is the only sign.
            if (!nearby && coord::instance().can_act(actor, coord::Module::defend_position,
                                                     coord::Priority::defend_position, read<unsigned>(actor, 0xC0),
                                                     w.now))
                release("released by another order");
        } else if (!nearby) {
            release("released, far from his post");
        } else if (const auto cover = read<Address>(actor, 0xdc0); cover && read<int>(cover, 0x24)) {
            p->goal = at; // the squad put him in other cover close by: that is his place now
            note("adopted new cover");
        } else if (p->returns < 3) {
            again("pulled off, sent back");
        } else {
            p->goal = at; // he keeps being pulled out: at least get him down where he is
            p->returns = 0;
            if (go_prone && s::live_runtime(w)) go_prone(actor);
            note("pulled off again, prone here");
        }
        break;
    }
    }
}
// For the actor coordinator: a man with a post is spoken for (tactical moves and pursuit leave him alone).
inline bool posted(Address actor) {
    return detail::post_count && detail::post_of(actor);
}
} // namespace goh::defend_position
