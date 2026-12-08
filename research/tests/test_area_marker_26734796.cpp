// Area marker: offline fixture for the marker scan and the ring's least size.
#include "../../mods/area_marker.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace dp = goh::area_marker;
namespace s = goh::ai_support;
using goh::runtime::Address;

namespace {
struct Entity {
    alignas(16) unsigned char bytes[0x600]{};
    Entity(const char* name, unsigned id) {
        bytes[0x30] = 1; // live, not an actor
        std::memcpy(bytes + 0xC0, &id, sizeof id);
        const std::size_t len = std::strlen(name), cap = 15;
        assert(len <= cap);
        std::memcpy(bytes + 0xF0, name, len); // short native string: text held inline
        std::memcpy(bytes + 0x100, &len, sizeof len);
        std::memcpy(bytes + 0x108, &cap, sizeof cap);
    }
    Address ptr() const {
        return reinterpret_cast<Address>(bytes);
    }
};
struct Scene {
    alignas(16) unsigned char bytes[0x80]{};
    std::vector<Address> list;
    std::vector<std::unique_ptr<Entity>> owned;
    Address add(const char* name) {
        owned.push_back(std::make_unique<Entity>(name, 100u + static_cast<unsigned>(owned.size())));
        list.push_back(owned.back()->ptr());
        const Address first = reinterpret_cast<Address>(list.data()), end = first + list.size() * sizeof(Address);
        std::memcpy(bytes + 0x48, &first, sizeof first);
        std::memcpy(bytes + 0x50, &end, sizeof end);
        return owned.back()->ptr();
    }
    s::World world(std::uint32_t now) const {
        return {0, reinterpret_cast<Address>(bytes), now, 1.f, 30.f}; // 30 ticks a second
    }
};
unsigned found(const s::World& w) {
    unsigned n = 0;
    dp::scan(w, [&](Address) { ++n; });
    return n;
}
} // namespace

int main() {
    dp::reset();
    Scene scene;
    scene.add("sandbag");
    assert(found(scene.world(100)) == 0);

    // A new marker is reported once, and only after the half-second throttle has passed.
    const Address first = scene.add("defend_zone");
    assert(found(scene.world(105)) == 0);
    assert(found(scene.world(115)) == 1 && dp::stat_markers_seen == 1);
    assert(found(scene.world(200)) == 0);
    scene.add("defend_zone"); // a second marker
    assert(found(scene.world(250)) == 1);
    assert(dp::is_marker("defend_zone") && !dp::is_marker("sandbag"));
    scene.add("defend_zone_vis"); // a longer name is not the marker
    assert(found(scene.world(300)) == 0);

    // A marker that is no longer live is skipped; one that returns under a new id is new.
    std::memset(reinterpret_cast<void*>(first + 0x30), 0, 1);
    scene.add("defend_zone");
    assert(found(scene.world(400)) == 1);

    // More live markers than the table holds: the surplus is ignored, never reported again and again.
    for (unsigned i = 0; i < 600; ++i)
        scene.add("defend_zone");
    assert(found(scene.world(500)) == 510); // 512 slots, two already taken by the live markers above
    assert(found(scene.world(600)) == 0);
    // When remembered markers disappear, their slots are reused for the ones that were waiting.
    for (std::size_t i = 4; i < 8; ++i)
        std::memset(reinterpret_cast<void*>(scene.list[i] + 0x30), 0, 1);
    assert(found(scene.world(700)) == 4);

    // A new scene and time running backwards (a reload) both start afresh, and the markers already on
    // the ground then are old orders: remembered, never reported.
    Scene small;
    small.add("defend_zone");
    assert(found(small.world(800)) == 0 && dp::stat_markers_seen == 0);
    small.add("defend_zone");
    assert(found(small.world(900)) == 1);
    assert(found(small.world(10)) == 0); // reset, but 10 ticks is inside the first half second
    assert(found(small.world(20)) == 0); // both are old now
    small.add("defend_zone");
    assert(found(small.world(40)) == 1);

    // Game time standing at zero must not scan on every call.
    dp::reset();
    Scene paused;
    unsigned at_zero = 0;
    for (int i = 0; i < 5; ++i)
        at_zero += found(paused.world(0));
    assert(at_zero == 0);
    assert(found(paused.world(15)) == 0);
    paused.add("defend_zone");
    assert(found(paused.world(30)) == 1);

    const auto near_value = [](float a, float b) { return std::fabs(a - b) < .01f; };
    assert(near_value(dp::ring_floor(1, 20.f), 5.f * 20.f)); // one man: the ring a click shows
    assert(dp::ring_floor(8, 20.f) > 12.5f * 20.f);
    assert(near_value(dp::ring_floor(16, 20.f), std::sqrt(16 * dp::packed / 3.14159265f) * 20.f));
    // a click among the men has no front; one beyond them has
    assert(!dp::has_front(40.f, 30.f, 20.f) && !dp::has_front(100.f, 150.f, 20.f) && dp::has_front(100.f, 30.f, 20.f));
    std::puts("area marker: ok");
    return 0;
}
