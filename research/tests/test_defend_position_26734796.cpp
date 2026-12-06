// Defend position, stage 0: offline fixture for the marker scan (discovery, de-duplication, throttle, reset).
#include "../../mods/defend_position_module.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace dp = goh::defend_position;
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
    dp::scan(w, [&](Address, dp::Kind) { ++n; });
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
    scene.add("defend_line"); // the other kind of marker
    assert(found(scene.world(250)) == 1);
    assert(dp::kind_of("defend_line") == dp::Kind::line && dp::kind_of("defend_zone") == dp::Kind::around &&
           dp::kind_of("sandbag") == dp::Kind::none);
    scene.add("defend_zone_vis"); // a longer name is not the marker
    assert(found(scene.world(300)) == 0);

    // A marker that is no longer live is skipped; one that returns under a new id is new.
    std::memset(reinterpret_cast<void*>(first + 0x30), 0, 1);
    scene.add("defend_zone");
    assert(found(scene.world(400)) == 1);

    // More live markers than the table holds: the surplus is ignored, never reported again and again.
    for (unsigned i = 0; i < 40; ++i)
        scene.add("defend_zone");
    assert(found(scene.world(500)) == 30); // 32 slots, two already taken by the live markers above
    assert(found(scene.world(600)) == 0);
    // When remembered markers disappear, their slots are reused for the ones that were waiting.
    for (std::size_t i = 4; i < 8; ++i)
        std::memset(reinterpret_cast<void*>(scene.list[i] + 0x30), 0, 1);
    assert(found(scene.world(700)) == 4);

    // Time running backwards (a reload) and a new scene both start afresh.
    Scene small;
    small.add("defend_zone");
    assert(found(small.world(800)) == 1 && dp::stat_markers_seen == 1);
    assert(found(small.world(10)) == 0); // reset, but 10 ticks is inside the first half second
    assert(found(small.world(20)) == 1);

    // Game time standing at zero must not re-report on every call.
    dp::reset();
    Scene paused;
    paused.add("defend_zone");
    unsigned at_zero = 0;
    for (int i = 0; i < 5; ++i)
        at_zero += found(paused.world(0));
    assert(at_zero == 0);
    assert(found(paused.world(15)) == 1);

    // The drag's length is read from the marker's world bounding box, corrected for its turn.
    {
        Entity marker("defend_zone", 900);
        alignas(16) unsigned char box[0x40]{};
        const Address box_ptr = reinterpret_cast<Address>(box);
        std::memcpy(marker.bytes + 0x5A8, &box_ptr, sizeof box_ptr);
        const auto place = [&](float half) {
            const float lo[3] = {100.f - half, 200.f - half, -5.f}, hi[3] = {100.f + half, 200.f + half, 9.f};
            const float pos[3] = {100.f, 200.f, 0.f};
            std::memcpy(box + 0x08, lo, sizeof lo);
            std::memcpy(box + 0x14, hi, sizeof hi);
            std::memcpy(marker.bytes + 0x74, pos, sizeof pos);
        };
        const auto near_value = [](float a, float b) { return std::fabs(a - b) < .002f; };
        place(dp::unscaled_side / 2);
        assert(near_value(dp::drag_scale(marker.ptr(), 0.f), 1.f));
        place(dp::unscaled_side);
        assert(near_value(dp::drag_scale(marker.ptr(), 1.5708f), 2.f));
        place(dp::unscaled_side / 2 * 1.41421f); // a square turned 45 degrees fills a wider box
        assert(near_value(dp::drag_scale(marker.ptr(), .7854f), 1.f));
        const float off[3] = {5000.f, 200.f, 0.f}; // a box that does not contain the marker is not its box
        std::memcpy(marker.bytes + 0x74, off, sizeof off);
        assert(dp::drag_scale(marker.ptr(), 0.f) == 0.f);
        Entity bare("defend_zone", 901);
        assert(dp::drag_scale(bare.ptr(), 0.f) == 0.f);
    }

    std::puts("Defend position stage 0: marker scan fixtures passed.");
    return 0;
}
