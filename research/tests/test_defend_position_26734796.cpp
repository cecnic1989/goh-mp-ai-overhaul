// Defend position: offline fixture for the marker scan, the drag length and the post policy.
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
    small.add("defend_line");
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
        place((dp::box_side + dp::box_margin) / 2);
        assert(near_value(dp::drag_scale(marker.ptr(), 0.f), 1.f));
        place((dp::box_side * 2 + dp::box_margin) / 2);
        assert(near_value(dp::drag_scale(marker.ptr(), 1.5708f), 2.f));
        place((dp::box_side + dp::box_margin) / 2 * 1.41421f); // a square turned 45 degrees fills a wider box
        assert(near_value(dp::drag_scale(marker.ptr(), .7854f), 1.f));
        const float off[3] = {5000.f, 200.f, 0.f}; // a box that does not contain the marker is not its box
        std::memcpy(marker.bytes + 0x74, off, sizeof off);
        assert(dp::drag_scale(marker.ptr(), 0.f) == 0.f);
        Entity bare("defend_zone", 901);
        assert(dp::drag_scale(bare.ptr(), 0.f) == 0.f);
    }

    { // where the posts go
        namespace p = dp::policy;
        const auto near_value = [](float a, float b) { return std::fabs(a - b) < .01f; };
        const s::Vec3 start{100.f, 200.f, 7.f}, east{1.f, 0.f, 0.f};
        // four men on a 80-unit line: evenly spread, half a gap in from each end, on the marker's height
        assert(near_value(p::line_spot(start, east, 80.f, 0, 4).x, 110.f));
        assert(near_value(p::line_spot(start, east, 80.f, 3, 4).x, 170.f));
        assert(near_value(p::line_spot(start, east, 80.f, 3, 4).y, 200.f) && p::line_spot(start, east, 80.f, 0, 1).z == 7.f);
        // staggered: neighbours on opposite sides of the row, never nudged past half a gap
        for (unsigned i = 0; i < 12; ++i) {
            assert(p::stagger(i).across * p::stagger(i + 1).across < 0.f);
            assert(std::fabs(p::stagger(i).along) < .5f);
        }
        assert(near_value(p::line_spot(start, east, 80.f, 0, 4, .5f).x, 120.f));
        assert(near_value(p::line_spot(start, east, 80.f, 0, 1).x, 140.f)); // one man: the middle
        // ring: first man due +X, a quarter of the men later due +Y
        assert(near_value(p::ring_spot(start, 50.f, 0, 4).x, 150.f) && near_value(p::ring_spot(start, 50.f, 1, 4).y, 250.f));
        // a click gives the ring as drawn, widened for many men; a drag sets it
        assert(near_value(p::ring_radius(1.f, 2, 20.f), 100.f));                      // the ring as drawn: 5 m
        assert(near_value(p::ring_radius(1.f, 16, 20.f), 16 * 3.f * 20.f / p::turn)); // 3 m of perimeter a man
        assert(near_value(p::ring_radius(.5f, 16, 20.f), 50.f) && near_value(p::ring_radius(3.f, 2, 20.f), 300.f));
        assert(dp::drag_metres(dp::Kind::line) == 10.f && dp::drag_metres(dp::Kind::around) == 5.f);
        // the front is the side away from where the men come from
        assert(near_value(p::front(start, east, 80.f, {140.f, 100.f, 0.f}).y, 1.f));
        assert(near_value(p::front(start, east, 80.f, {140.f, 300.f, 0.f}).y, -1.f));
    }

    std::puts("Defend position: marker scan and post policy fixtures passed.");
    return 0;
}
