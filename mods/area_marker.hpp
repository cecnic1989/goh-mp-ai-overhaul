#pragma once

#include "ai_support_26734796.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

// An area order's input: a marker entity the player places with a click or a drag (a ring on the
// ground), read for its centre, the direction of the drag, its size and the men who placed it.
// Fortify position used it until it became a plain toggle (2026-12-07). No feature reads it now: it is
// kept, with its offline test, for an order that sends men somewhere (an advance, a search of a
// circle). The file-mod sources of the marker and its action are in filemod/src/area_marker/ and are
// not built into the file mod. Measurements: research/notes/defend-position-26734796.md, "The gesture
// and the ring" and "Who placed it".
// Position: entity+0x74. Direction: yaw = atan2(m[1], m[0]) of the 3x3 at entity+0x50; with the
// action's Rotation -90 the marker's own +X axis points along the drag. A plain click reads yaw -90
// and scale 1.
namespace goh::area_marker {
namespace s = ai_support;
using runtime::Address;
using runtime::Byte;
using runtime::Tick;
using s::read;

// The marker entity's name, also its {props} tag (filemod/src/area_marker/defend_zone.def).
inline constexpr char marker_name[] = "defend_zone";
inline bool is_marker(std::string_view entity_name) {
    return entity_name == marker_name;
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
} // namespace detail

// The radius of the ring the marker shows on the ground, in metres (filemod/src/area_marker/defend_zone.def).
inline constexpr float ring_metres = 5.f;

// The drag that placed the marker also scales it (action keyword ScaleFromSize: one unit of scale for
// every ring_metres of drag). The scale is not in the entity's own transform; it shows in the world
// bounding box of its placement volume, reached through the pointer at +0x5A8 (min at +8, max at +0x14).
// Unturned, that box is a square of box_side * scale + box_margin (measured in game against markers
// clicked at both ends of the drags, with sides of 364 and 200: within 1 percent each time). A drag
// shorter than ring_metres gives a scale below 1.
// Returns 1 for an undragged marker, 0 if unreadable.
inline constexpr float box_side = 200.f; // filemod/src/area_marker/defend_zone.def; research/tests/test_filemod.py checks it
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
        const auto brain = s::user_human(a);
        if (!brain || !s::native<s::Test>(0x91B190)(brain)) return;
        const auto group = read<Address>(brain, 0x100);
        if (group && !p.has(group) && p.group_count < p.groups.size()) p.groups[p.group_count++] = group;
    });
    if (p.group_count)
        s::actors(w, [&](Address a) {
            if (const auto brain = s::user_human(a); brain && p.has(read<Address>(brain, 0x100))) ++p.men;
        });
    return p;
}


// The least ring for a squad.
inline constexpr float turn = 6.2831853f;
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

inline void reset() {
    detail::scene = 0;
    detail::last_scan = 0;
    detail::known_count = 0;
    detail::primed = false;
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
}
} // namespace goh::area_marker
