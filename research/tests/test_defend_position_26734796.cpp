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

    { // where the posts go
        namespace p = dp::policy;
        const auto near_value = [](float a, float b) { return std::fabs(a - b) < .01f; };
        const s::Vec3 start{100.f, 200.f, 7.f};
        { // the soldier's decision
            using A = p::Act;
            assert(p::decide({}) == A::stay);
            // shells: down once, then he stays down while they fall, and gets up when they stop
            assert(p::decide({.shells = 1}) == A::hit_deck && p::decide({.shells = 3, .down = true}) == A::stay);
            assert(p::decide({.down = true}) == A::get_up);
            // nobody runs while shells fall, whatever else he sees
            assert(p::decide({.shells = 1, .down = true, .armour_close = true, .beside_loss = true}) == A::stay);
            // armour: only a man who cannot fight it breaks its line of sight
            assert(p::decide({.armour_close = true}) == A::break_sight);
            assert(p::decide({.armour_close = true, .fights_armour = true}) == A::stay);
            // nor a man whose cover stands between him and it
            assert(p::decide({.armour_close = true, .shielded = true}) == A::stay);
            assert(p::decide({.armour_close = true, .shielded = true, .beside_loss = true}) == A::ask_squad);
            // "between": within about 60 degrees of the side his cover faces
            assert(p::same_side({0, 0, 0}, {100, 10, 0}, {50, 0, 0}) && p::same_side({0, 0, 0}, {50, 50, 0}, {50, 0, 0}));
            assert(!p::same_side({0, 0, 0}, {0, 100, 0}, {50, 0, 0}) && !p::same_side({0, 0, 0}, {-80, 0, 0}, {50, 0, 0}));
            assert(!p::same_side({0, 0, 0}, {0, 0, 0}, {50, 0, 0}));
            // a loss beside him: the squad is asked, armour comes first
            assert(p::decide({.beside_loss = true}) == A::ask_squad);
            assert(p::decide({.armour_close = true, .beside_loss = true}) == A::break_sight);
            assert(p::decide({.armour_close = true, .fights_armour = true, .beside_loss = true}) == A::ask_squad);
        }
        { // the refuge lies away from the danger and away from the enemy, at the asked distance
            const s::Vec3 man{0, 0, 0}, r = p::refuge(man, {10, 0, 0}, {0, 10, 0}, 100.f);
            assert(r.x < -60.f && r.y < -60.f && near_value(std::hypot(r.x, r.y), 100.f));
            const s::Vec3 on_him = p::refuge(man, man, {0, 10, 0}, 50.f); // the danger is where he stands
            assert(near_value(on_him.y, -50.f) && near_value(on_him.x, 0.f));
        }
        // a man shifts only beside a loss, not twice in a row, one at a time, and only when orderable
        assert(p::may_shift(true, false, false, true));
        assert(!p::may_shift(false, false, false, true) && !p::may_shift(true, true, false, true));
        assert(!p::may_shift(true, false, true, true) && !p::may_shift(true, false, false, false));
        // the area's spots: inside the ring, on the marker's height, spread out
        for (unsigned n : {1u, 4u, 9u, 16u}) {
            float nearest = 1e9f;
            for (unsigned i = 0; i < n; ++i) {
                const auto a = p::area_spot(start, 100.f, i, n);
                assert(std::hypot(a.x - start.x, a.y - start.y) < 100.f && a.z == start.z);
                for (unsigned j = i + 1; j < n; ++j) {
                    const auto b = p::area_spot(start, 100.f, j, n);
                    nearest = std::min(nearest, std::hypot(a.x - b.x, a.y - b.y));
                }
            }
            assert(n == 1 || nearest > 100.f / std::sqrt(static_cast<float>(n))); // nobody on top of another
        }
        assert(!near_value(p::area_spot(start, 100.f, 1, 4, 1.2f).x, p::area_spot(start, 100.f, 1, 4).x));
        // the area: the 5 m ring shown, or `room` square metres a man
        assert(near_value(p::area_radius(2, 20.f), std::sqrt(2 * p::room / 3.14159265f) * 20.f) && p::area_radius(1, 20.f) >= 100.f);
        assert(near_value(p::area_radius(16, 20.f), std::sqrt(16 * p::room / 3.14159265f) * 20.f));
        { // the plan: cover first, only its shielded side, the rest of the men behind the cover line
            const p::Vec3 centre{0, 0, 3.f}, north{0, 1.f, 0}; // the threat is to the north (+y)
            // a sandbag row along y = 40: its south face shields, its north face does not
            std::vector<p::Place> places;
            for (int x = -200; x <= 200; x += 20) {
                places.push_back({{static_cast<float>(x), 30.f, 0}, 5, true});
                places.push_back({{static_cast<float>(x), 50.f, 0}, 5, false});
            }
            places.push_back({{500.f, 30.f, 0}, 5, true}); // shielded, but outside the area
            std::array<p::Planned, 8> out{};
            p::plan(centre, 120.f, north, places.data(), static_cast<unsigned>(places.size()), 8, 20.f, out.data());
            unsigned in_cover = 0;
            for (unsigned i = 0; i < 8; ++i) {
                in_cover += out[i].cover;
                assert(out[i].at.z == centre.z);
                if (out[i].cover)
                    assert(out[i].at.y == 30.f && std::fabs(out[i].at.x) <= 100.f); // the shielded face, in the area
                else
                    assert(out[i].at.y <= 30.f - p::open_gap * p::close_rows * 20.f + .01f); // in the open: behind the cover line
                for (unsigned j = i + 1; j < 8; ++j) // nobody on top of another
                    assert(std::hypot(out[i].at.x - out[j].at.x, out[i].at.y - out[j].at.y) >= 2.f * 20.f - .01f);
            }
            assert(in_cover == 3); // places 1 m apart, men in cover 5 m: every fifth place
            { // cover found further out (a click looks wider): taken, but the men in the open stay in the ring
                const p::Place far_bag{{0, 400.f, 0}, 5, true};
                std::array<p::Planned, 6> six{};
                p::plan(centre, 120.f, north, &far_bag, 1, 6, 20.f, six.data(), 600.f);
                assert(six[0].cover && six[0].at.y == 400.f);
                for (unsigned i = 1; i < 6; ++i) assert(!six[i].cover && std::hypot(six[i].at.x, six[i].at.y) <= 120.01f);
            }
            { // room enough (a 30 m ring): a man in the open lies open_gap from every other man, in cover or not
                std::array<p::Planned, 12> wide{};
                p::plan(centre, 600.f, north, places.data(), static_cast<unsigned>(places.size()), 12, 20.f, wide.data());
                for (unsigned i = 0; i < 12; ++i)
                    for (unsigned j = i + 1; j < 12; ++j) {
                        const float apart = std::hypot(wide[i].at.x - wide[j].at.x, wide[i].at.y - wide[j].at.y);
                        if (!wide[i].cover || !wide[j].cover) assert(apart >= p::open_gap * 20.f - .01f);
                    }
            }
            { // the ring a click gives eight men, a wall for two in it: the six in the open keep open_gap
                const p::Place wall[]{{{0, 0, 0}, 5, true}, {{100.f, 0, 0}, 5, true}};
                std::array<p::Planned, 8> eight{};
                const float ring = p::area_radius(8, 20.f);
                p::plan(centre, ring, north, wall, 2, 8, 20.f, eight.data());
                for (unsigned i = 0; i < 8; ++i) {
                    assert(eight[i].cover == (i < 2) && std::hypot(eight[i].at.x, eight[i].at.y) <= ring + .01f);
                    for (unsigned j = i + 1; j < 8; ++j)
                        if (!eight[j].cover)
                            assert(std::hypot(eight[i].at.x - eight[j].at.x, eight[i].at.y - eight[j].at.y) >=
                                   p::open_gap * .75f * 20.f - .01f);
                }
            }
            { // no cover, and only the east half of the ring sees towards the enemy: the men lie there
                std::array<p::Planned, 4> four{};
                const float ring = p::area_radius(8, 20.f);
                p::plan(centre, ring, north, nullptr, 0, 4, 20.f, four.data(), 0.f, [](p::Vec3 at) { return at.x > 0; });
                for (unsigned i = 0; i < 4; ++i) {
                    assert(four[i].at.x > 0 && std::hypot(four[i].at.x, four[i].at.y) <= ring + .01f);
                    for (unsigned j = i + 1; j < 4; ++j)
                        assert(std::hypot(four[i].at.x - four[j].at.x, four[i].at.y - four[j].at.y) >=
                               p::open_gap * .75f * 20.f - .01f);
                }
                // nowhere sees: the even spread all the same
                p::plan(centre, ring, north, nullptr, 0, 4, 20.f, four.data(), 0.f, [](p::Vec3) { return false; });
                for (unsigned i = 0; i < 4; ++i) assert(near_value(four[i].at.x, p::area_spot(centre, ring, i, 4).x));
            }
            // one or two men: the cover nearest the centre
            p::plan(centre, 120.f, north, places.data(), static_cast<unsigned>(places.size()), 2, 20.f, out.data());
            assert(out[0].cover && out[1].cover && out[0].at.x == 0.f && std::fabs(out[1].at.x) == 100.f);
            // no usable cover: staggered spots filling the area
            for (auto& place : places) place.usable = false;
            p::plan(centre, 120.f, north, places.data(), static_cast<unsigned>(places.size()), 6, 20.f, out.data());
            for (unsigned i = 0; i < 6; ++i)
                assert(!out[i].cover && std::hypot(out[i].at.x, out[i].at.y) < 120.f);
        }
        { // a ring too small for rows behind the cover: the men still lie inside it, nobody on another
            const p::Vec3 centre{0, 0, 0}, north{0, 1.f, 0};
            const p::Place bag{{0, -80.f, 0}, 5, true}; // cover at the rear edge: no room behind it
            std::array<p::Planned, 8> out{};
            const float ring = p::ring_floor(8, 20.f);
            assert(near_value(p::ring_floor(1, 20.f), 5.f * 20.f)); // one man: the ring a click shows
            assert(p::ring_floor(8, 20.f) > 12.5f * 20.f && p::ring_floor(8, 20.f) < p::area_radius(8, 20.f));
            assert(near_value(p::ring_floor(16, 20.f), std::sqrt(16 * p::packed / 3.14159265f) * 20.f));
            p::plan(centre, ring, north, &bag, 1, 8, 20.f, out.data());
            assert(out[0].cover);
            for (unsigned i = 0; i < 8; ++i) {
                assert(std::hypot(out[i].at.x, out[i].at.y) <= ring + .01f);
                for (unsigned j = i + 1; j < 8; ++j)
                    assert(std::hypot(out[i].at.x - out[j].at.x, out[i].at.y - out[j].at.y) >= 20.f - .01f);
            }
            // all-round (no facing): cover, then the even spread, everybody inside
            p::plan(centre, 120.f, {}, &bag, 1, 6, 20.f, out.data());
            for (unsigned i = 0; i < 6; ++i) {
                assert(out[i].cover == (i == 0) && std::hypot(out[i].at.x, out[i].at.y) <= 120.01f);
                for (unsigned j = i + 1; j < 6; ++j)
                    assert(std::hypot(out[i].at.x - out[j].at.x, out[i].at.y - out[j].at.y) >= 2.f * 20.f - .01f);
            }
        }
        // a click among the men has no front; one beyond them has
        assert(!p::has_front(40.f, 30.f, 20.f) && !p::has_front(100.f, 150.f, 20.f) && p::has_front(100.f, 30.f, 20.f));
        { // all-round, a place is judged against an enemy straight out from the centre through it
            const auto t = p::outward({0, 0, 1.f}, {0, 50.f, 1.f}, 1200.f, {});
            assert(near_value(t.x, 0.f) && near_value(t.y, 1250.f));
            assert(near_value(p::outward({0, 0, 0}, {0, 0, 0}, 1200.f, {7.f, 8.f, 0}).x, 7.f));
        }
        // roles, facing an enemy: submachine gun forward, medic and sniper back, machine gun on the
        // axis, anti-tank on a flank; a rifleman has no preference
        using R = p::Role;
        // cover outweighs where a spot lies, for every specialist; the machine gunner claims first
        for (const R role : p::by_claim)
            assert(p::suits(role, true, -1.f, 1.f, 1.f, true) > p::suits(role, true, 1.f, 0, 0, false) &&
                   p::suits(role, true, 1.f, 0, 0, true) > p::suits(role, true, -1.f, 1.f, 1.f, false) &&
                   p::suits(role, false, 0, 0, 0, true) > p::suits(role, false, 0, 0, 1.f, false));
        assert(p::by_claim[0] == R::mg && p::suits(R::rifle, true, 0, 0, 0, true) == 0.f);
        assert(p::suits(R::smg, true, .8f, 0, .8f) > p::suits(R::smg, true, -.8f, 0, .8f));
        // the medic: the middle of the position, and behind it rather than in front
        assert(p::suits(R::medic, true, 0, 0, 0) > p::suits(R::medic, true, -.8f, 0, .8f) &&
               p::suits(R::medic, true, -.5f, 0, .5f) > p::suits(R::medic, true, .5f, 0, .5f));
        assert(p::suits(R::sniper, true, -.6f, .5f, .8f) > p::suits(R::sniper, true, .6f, .5f, .8f));
        assert(p::suits(R::mg, true, .3f, 0, .3f) > p::suits(R::mg, true, .3f, .8f, .9f));
        assert(p::suits(R::at, true, 0, .9f, .9f) > p::suits(R::at, true, .9f, 0, .9f));
        assert(p::suits(R::rifle, true, .9f, 0, .9f) == p::suits(R::rifle, false, 0, 0, 0));
        // all round: medic and sniper inside, the others on the edge
        assert(p::suits(R::medic, false, 0, 0, .1f) > p::suits(R::medic, false, 0, 0, .9f));
        assert(p::suits(R::mg, false, 0, 0, .9f) > p::suits(R::mg, false, 0, 0, .1f));
    }

    std::puts("Defend position: marker scan and post policy fixtures passed.");
    return 0;
}
