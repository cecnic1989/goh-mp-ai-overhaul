#pragma once

#include "ai_support_26734796.hpp"
#include <algorithm>
#include <array>
#include <cmath>

// Defend position, stage 0: a read-only probe. The companion file mod (filemod/) lets the player place
// two kinds of marker entity: "defend_line" (a line to hold) and "defend_zone" (an all-round position).
// This probe finds new markers and logs what the DLL can read from them: kind, spot, the direction and
// length of the placing drag, and the men who placed it. The marker's own +X axis points
// along the drag (the action's Rotation -90), so the drag runs along (cos yaw, sin yaw) in the world.
// A plain click reads the same as a scale-1 drag at yaw 0: the next stage must choose a rule for that.
// The probe changes nothing in the game and only runs when the log level is verbose.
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
inline std::array<s::Identity, 32> known{};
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
// The player's own human soldiers: returns the brain, or 0 for anything else.
inline Address user_human(Address a) {
    if (!(read<Byte>(a, 0x30) & 4)) return 0;
    const auto brain = read<Address>(a, 0xdc8);
    return brain && read<Address>(brain, 0x38) == a && (read<unsigned>(brain, 0x398) & 3) == 1 ? brain : 0;
}
} // namespace detail

// The drag that placed the marker also scales it (action keyword ScaleFromSize). The scale is not in the
// entity's own transform; it shows in the world bounding box of its placement volume: a square of
// `unscaled_side` units (the Box in filemod/src/defend_*.def plus a margin the engine adds), axis-aligned,
// reached through the pointer at +0x5A8 (min at +8, max at +0x14). Returns 1 for an undragged marker, 0
// if unreadable. Whether the margin grows with the scale is not settled: if it does not, results away
// from 1 are off by up to about 5 percent.
inline constexpr float box_side = 364.f; // research/tests/test_filemod.py holds the .def files to this
inline constexpr float unscaled_side = box_side + 20.f;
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
    return wx / (turn * unscaled_side);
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

namespace detail {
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
        ++stat_markers_seen;
        found(e, kind);
    });
}
// Call from the serial actor callback.
inline void probe(const s::World& w) {
    if (log::enabled(log::Level::verbose)) scan(w, [&](Address e, Kind kind) { detail::report(w, e, kind); });
}
} // namespace goh::defend_position
