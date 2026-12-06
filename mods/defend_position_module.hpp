#pragma once

#include "ai_support_26734796.hpp"
#include <array>
#include <cmath>

// Defend position, stage 0: a read-only probe. The companion file mod (filemod/) lets the player place a
// "defend_zone" marker entity. This probe finds new markers and logs what the DLL can read from them, so
// the next stage knows whether position, facing and the placing squad are available. It changes nothing
// in the game and only runs when the log level is verbose.
namespace goh::defend_position {
namespace s = ai_support;
using runtime::Address;
using runtime::Byte;
using runtime::Tick;
using s::read;

inline constexpr std::string_view marker_name = "defend_zone";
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
    return s::tag(s::span(read<Address>(e, 0x548), 0x330), marker_name.data());
}
// A first guess at "who placed it": user-controlled humans for which native 0x91B190 is true when the
// marker is first seen. Unreliable on two counts: other modules read that native as "locked" or
// "loaded", and the marker is seen up to half a second (or, if queued, much longer) after the order.
inline void count_selected(const s::World& w, unsigned& selected, unsigned& owner_mask) {
    s::actors(w, [&](Address a) {
        if (!(read<Byte>(a, 0x30) & 4)) return;
        const auto brain = read<Address>(a, 0xdc8);
        if (!brain || read<Address>(brain, 0x38) != a || (read<unsigned>(brain, 0x398) & 3) != 1) return;
        if (!s::native<s::Test>(0x91B190)(brain)) return;
        ++selected;
        if (const unsigned o = s::owner(a); o < 18) owner_mask |= 1u << o;
    });
}
inline void report(const s::World& w, Address e) {
    const auto m = read<std::array<float, 12>>(e, 0x50); // 3x3 rotation, then the position (+0x74)
    const bool live = s::live_runtime(w);
    unsigned selected = 0, owner_mask = 0;
    if (live) count_selected(w, selected, owner_mask);
    const auto exts = s::span(read<Address>(e, 0x578), 0);
    const long long ext_count =
        exts.valid(sizeof(Address), 1024) ? static_cast<long long>((exts.end - exts.first) / sizeof(Address)) : -1;
    const unsigned local_player = live ? read<Byte>(w.base, runtime::table().glob.local_player) : 0u;
    log::write(log::Level::verbose,
               "DEFEND-PROBE marker #%u ptr=0x%llx id=%u flags30=0x%02x flags38=0x%x yaw_deg=%.1f "
               "m=[%.3f %.3f %.3f | %.3f %.3f %.3f | %.3f %.3f %.3f] pos=(%.1f %.1f %.1f) "
               "prop=%d extenders=%lld selected_humans=%u owner_mask=0x%x local_player=%u",
               stat_markers_seen.load(), static_cast<unsigned long long>(e), read<unsigned>(e, 0xC0),
               static_cast<unsigned>(read<Byte>(e, 0x30)), read<unsigned>(e, 0x38),
               std::atan2(m[1], m[0]) * 57.29578f, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10],
               m[11], has_prop(e) ? 1 : 0, ext_count, selected, owner_mask, local_player);
}
} // namespace detail

inline void reset() {
    detail::scene = 0;
    detail::last_scan = 0;
    detail::known_count = 0;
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
        if (s::native_string(e + 0xF0) != marker_name || d::is_known(e) || !d::remember(e)) return;
        ++stat_markers_seen;
        found(e);
    });
}
// Call from the serial actor callback.
inline void probe(const s::World& w) {
    if (log::enabled(log::Level::verbose)) scan(w, [&](Address e) { detail::report(w, e); });
}
} // namespace goh::defend_position
