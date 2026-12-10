// Fortify (defend) position: offline fixture for the button press and the post policy.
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
// An action object as far as `pressed` reads it: the name, an inline native string at +0x440.
struct Action {
    alignas(16) unsigned char bytes[0x460]{};
    explicit Action(const char* name) {
        const std::size_t len = std::strlen(name), cap = 15;
        assert(len <= cap);
        std::memcpy(bytes + 0x440, name, len);
        std::memcpy(bytes + 0x450, &len, sizeof len);
        std::memcpy(bytes + 0x458, &cap, sizeof cap);
    }
    Address ptr() const {
        return reinterpret_cast<Address>(bytes);
    }
};
} // namespace

int main() {
    dp::reset();
    { // only our own action's press is claimed; an empty selection is claimed and asks for nothing
        const Action ours("defend_position"), other("engine_toggle");
        struct {
            Address first{}, end{};
        } nobody;
        assert(!dp::pressed(other.ptr(), reinterpret_cast<Address>(&nobody)) && dp::stat_presses == 0);
        assert(dp::pressed(ours.ptr(), reinterpret_cast<Address>(&nobody)) && dp::stat_presses == 1);
        assert(dp::detail::press_count == 0);
        assert(!dp::pressed(0, reinterpret_cast<Address>(&nobody)) && !dp::pressed(ours.ptr(), 0));
        dp::reset();
        assert(dp::stat_presses == 0);
    }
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
        static_assert(p::may_refill(false, false, false, true) && !p::may_refill(true, false, false, true) &&
                      !p::may_refill(false, true, false, true) && !p::may_refill(false, false, true, true) &&
                      !p::may_refill(false, false, false, false));
        // Who may have a lost place: a key man's place is the rifleman's who takes over; cover goes to a
        // man in the open, also a key man's cover once no rifleman is left for the weapon.
        static_assert(p::takes_place(true, true, true, false, true) && !p::takes_place(true, true, false, true, true) &&
                      p::takes_place(true, true, false, true, false) && !p::takes_place(true, false, false, true, false) &&
                      p::takes_place(false, true, false, true, true) && !p::takes_place(false, true, true, false, true) &&
                      !p::takes_place(false, false, true, true, true));
        // A fallen man's weapon: the machine gun and the anti-tank weapon; a rifleman's to take, one in
        // the open before one in cover.
        static_assert(p::key_weapon(p::Role::mg) && p::key_weapon(p::Role::at) && !p::key_weapon(p::Role::rifle) &&
                      !p::key_weapon(p::Role::sniper) && !p::key_weapon(p::Role::medic) && !p::key_weapon(p::Role::smg));
        static_assert(p::may_take_over(true, true, true) && p::may_take_over(true, false, false) &&
                      !p::may_take_over(true, false, true) && !p::may_take_over(false, true, false));
        static_assert(p::digs_for_others(p::Role::rifle) && p::digs_for_others(p::Role::smg) &&
                      !p::digs_for_others(p::Role::mg) && !p::digs_for_others(p::Role::medic) &&
                      !p::digs_for_others(p::Role::sniper) && !p::digs_for_others(p::Role::at));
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
                { // another squad's men lie on this ground: nobody of this plan within the spacing of them
                    std::array<p::Planned, 4> alone{}, beside{};
                    p::plan(centre, ring, north, nullptr, 0, 4, 20.f, alone.data(), 0.f, [](p::Vec3) { return 1u; });
                    const std::array<p::Vec3, 2> others{alone[0].at, alone[1].at};
                    p::plan(centre, ring, north, nullptr, 0, 4, 20.f, beside.data(), 0.f, [](p::Vec3) { return 1u; }, 0,
                            0.f, others.data(), 2);
                    for (unsigned i = 0; i < 4; ++i)
                        for (const auto& o : others)
                            assert(std::hypot(beside[i].at.x - o.x, beside[i].at.y - o.y) >= p::open_gap * .5f * 20.f - .01f);
                }
                // every spot sees, the northern ones further: the men take the best of them, still apart
                const auto north_best = [](p::Vec3 at) { return at.y > 225.f ? 30u : 10u; };
                p::plan(centre, ring, north, nullptr, 0, 4, 20.f, four.data(), 0.f, north_best);
                unsigned high = 0;
                for (unsigned i = 0; i < 4; ++i) {
                    high += four[i].at.y > 225.f;
                    for (unsigned j = i + 1; j < 4; ++j)
                        assert(std::hypot(four[i].at.x - four[j].at.x, four[i].at.y - four[j].at.y) >=
                               p::open_gap * .75f * 20.f - .01f);
                }
                assert(high >= 2); // the even spread alone puts one man there at most
                unsigned even_high = 0;
                for (unsigned i = 0; i < 4; ++i) even_high += p::area_spot(centre, ring, i, 4).y > 225.f;
                assert(even_high < high);
                // a grown area: a spot in the men's own ground is kept while it is worth three quarters
                // of the best further out, and given up for one that is worth much more
                for (const unsigned inner : {25u, 10u}) {
                    const auto rim_best = [&](p::Vec3 at) { return std::hypot(at.x, at.y) > ring ? 30u : inner; };
                    p::plan(centre, ring * 2, north, nullptr, 0, 4, 20.f, four.data(), 0.f, rim_best, 0, ring);
                    for (unsigned i = 0; i < 4; ++i)
                        assert((std::hypot(four[i].at.x, four[i].at.y) <= ring) == (inner == 25u));
                }
                // all spots about equally good: the even spread as it is
                p::plan(centre, ring, north, nullptr, 0, 4, 20.f, four.data(), 0.f,
                        [](p::Vec3 at) { return at.y > 150.f ? 30u : 25u; });
                for (unsigned i = 0; i < 4; ++i) assert(near_value(four[i].at.x, p::area_spot(centre, ring, i, 4).x));
                // cover: blind only when nothing straight ahead is seen
                static_assert(p::cover_view(0xf39) == 20 && p::cover_view(0xf00) == 0 && p::cover_view(0x001) == 1 &&
                              p::cover_view(0xfff) == p::view_best);
                // a spot's worth: nothing without two of the first three ranges straight ahead
                static_assert(p::view_worth(0xfff) == 3 * (1 + 2 + 3 + 5) && p::view_worth(0x001) == 0 &&
                              p::view_worth(0xff0) == 0 && p::view_worth(0x003) == 3 && p::view_worth(0x00f) == 11);
                // nowhere sees: the even spread all the same
                p::plan(centre, ring, north, nullptr, 0, 4, 20.f, four.data(), 0.f, [](p::Vec3) { return false; });
                for (unsigned i = 0; i < 4; ++i) assert(near_value(four[i].at.x, p::area_spot(centre, ring, i, 4).x));
            }
            // one or two men: the cover nearest the centre
            p::plan(centre, 120.f, north, places.data(), static_cast<unsigned>(places.size()), 2, 20.f, out.data());
            assert(out[0].cover && out[1].cover && out[0].at.x == 0.f && std::fabs(out[1].at.x) == 100.f);
            { // cover rated for its view: the nearest that sees well; a blind place last
                std::array<p::Place, 4> rated{{{{0, 0, 0}, 5, true, 0.f},
                                               {{200.f, 0, 0}, 5, true, 30.f},
                                               {{-300.f, 0, 0}, 5, true, 24.f},
                                               {{400.f, 0, 0}, 5, true, 10.f}}};
                std::array<p::Planned, 4> got{};
                p::plan(centre, 500.f, north, rated.data(), 4, 4, 20.f, got.data());
                assert(got[0].at.x == 200.f && got[1].at.x == -300.f && got[2].at.x == 400.f);
                // the blind place: not while a spot in the open sees; it beats lying blind in the open
                assert(got[0].cover && got[1].cover && got[2].cover && !got[3].cover);
                p::plan(centre, 500.f, north, rated.data(), 4, 4, 20.f, got.data(), 0.f, [](p::Vec3) { return false; });
                assert(got[3].cover && got[3].at.x == 0.f && got[3].worth == 0.f);
                rated[3].worth = -1.f; // not rated (a corner, a window): by nearness with those that see well
                rated[1].at.x = 450.f;
                p::plan(centre, 500.f, north, rated.data(), 4, 2, 20.f, got.data());
                assert(got[0].at.x == -300.f && got[1].at.x == 400.f);
                for (auto& place : rated) place.worth = 0.f; // all blind and no view in the open: the nearest
                p::plan(centre, 500.f, north, rated.data(), 4, 1, 20.f, got.data(), 0.f, [](p::Vec3) { return false; });
                assert(got[0].cover && got[0].at.x == 0.f);
                p::plan(centre, 500.f, north, rated.data(), 4, 1, 20.f, got.data());
                assert(!got[0].cover);
            }
            // kept cover is given up only by the machine gunner, the anti-tank man and the sniper, for twice the view
            static_assert(p::worth_moving(p::Role::at, 0.f, 25.f) && !p::worth_moving(p::Role::medic, 0.f, 33.f));
            // to them blind cover is no cover; the medic and the riflemen take it as cover
            static_assert(!p::counts_as_cover(p::Role::mg, true, 0.f) && p::counts_as_cover(p::Role::mg, true, -1.f) &&
                          p::counts_as_cover(p::Role::medic, true, 0.f) && !p::counts_as_cover(p::Role::medic, false, 9.f) &&
                          !p::counts_as_cover(p::Role::medic, true, 9.f, true, .5f) &&
                          p::counts_as_cover(p::Role::medic, true, 9.f, true, -.5f));
            // a medic in cover forward of the middle does not keep it
            static_assert(!p::keeps_cover(p::Role::medic, true, 1.f) && p::keeps_cover(p::Role::medic, true, -1.f) &&
                          p::keeps_cover(p::Role::medic, false, 1.f) && p::keeps_cover(p::Role::rifle, true, 1.f));
            // and only for a spot about as good as any
            static_assert(p::worth_moving(p::Role::mg, 0.f, 25.f) && p::worth_moving(p::Role::sniper, 12.f, 25.f) &&
                          !p::worth_moving(p::Role::mg, 13.f, 25.f) && !p::worth_moving(p::Role::mg, -1.f, 33.f) &&
                          !p::worth_moving(p::Role::mg, 0.f, 24.f) && !p::worth_moving(p::Role::rifle, 0.f, 33.f));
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
            const float ring = 260.f; // 13 m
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
        { // men in cover already keep their places: the others are planned around them
            const p::Vec3 centre{0, 0, 0}, north{0, 1.f, 0};
            const p::Place bag{{0, 60.f, 0}, 5, true};
            std::array<p::Planned, 4> out{};
            out[0] = {{-100.f, 40.f, 0}, true}; // he lies at a fence, 5 m left of the centre
            out[1] = {{20.f, 60.f, 0}, true};   // he is 1 m from the bag: nobody is sent to it
            p::plan(centre, 300.f, north, &bag, 1, 4, 20.f, out.data(), 0.f, [](p::Vec3) { return true; }, 2);
            assert(out[0].cover && out[0].at.x == -100.f && out[1].cover && out[1].at.x == 20.f);
            for (unsigned i = 2; i < 4; ++i) {
                assert(!out[i].cover && std::hypot(out[i].at.x, out[i].at.y) <= 300.f);
                assert(out[i].at.y <= 60.f - 10.f * 20.f + .01f); // a full spacing behind the foremost of them
                for (unsigned j = 0; j < i; ++j)
                    assert(std::hypot(out[i].at.x - out[j].at.x, out[i].at.y - out[j].at.y) >= 10.f * 20.f - .01f);
            }
        }
        { // the front is the way the men face; men facing every way have none
            const p::Vec3 north{0, 1.f, 0}, east{1.f, 0, 0}, south{0, -1.f, 0}, west{-1.f, 0, 0};
            const p::Vec3 same[]{north, north, north}, mixed[]{north, north, east}, around[]{north, east, south, west};
            assert(near_value(p::common_facing(same, 3).y, 1.f) && near_value(p::common_facing(same, 3).x, 0.f));
            const auto m = p::common_facing(mixed, 3);
            assert(m.y > m.x && m.x > 0.f && near_value(std::hypot(m.x, m.y), 1.f));
            const auto none = p::common_facing(around, 4);
            assert(none.x == 0.f && none.y == 0.f && p::common_facing(same, 0).y == 0.f);
            // The front: towards a known enemy first; else the leader's facing; else the men's; else all-round.
            // Enemies on every side give no direction, and the leader's facing stands.
            const p::Vec3 lead{-1, 0, 0};
            assert(p::front(same, 3, &lead).x == -1.f && near_value(p::front(same, 3, nullptr).y, 1.f) &&
                   p::front(around, 4, nullptr).x == 0.f && p::front(around, 4, nullptr).y == 0.f);
            const p::Vec3 foes[]{east, east, north};
            assert(p::front(same, 3, &lead, foes, 3).x > .8f && p::front(same, 3, &lead, around, 4).x == -1.f &&
                   p::front(same, 3, &lead, foes, 0).x == -1.f);
            // A defence beside it gives its front before the leader does; the enemy still comes first.
            const p::Vec3 next{0, -1, 0}, nobody{};
            assert(p::front(same, 3, &lead, foes, 0, &next).y == -1.f && p::front(same, 3, &lead, foes, 0, &nobody).x == -1.f &&
                   p::front(same, 3, &lead, foes, 3, &next).x > .8f);
            const p::Vec3 split[]{north, south, north}; // two against one: a third of the full length, under `agree`
            assert(p::common_facing(split, 3).y == 0.f);
        }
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
        // With a neighbour the machine gun takes its squad's outer flank, not the axis, and never the inner one.
        assert(p::suits(R::mg, true, .3f, .8f, .9f, false, .8f) > p::suits(R::mg, true, .3f, 0, .3f, false, 0) &&
               p::suits(R::mg, true, .3f, 0, .3f, false, 0) > p::suits(R::mg, true, .3f, .8f, .9f, false, -.8f));
        assert(p::suits(R::rifle, true, .9f, 0, .9f) == p::suits(R::rifle, false, 0, 0, 0));
        // all round: medic and sniper inside, the others on the edge
        assert(p::suits(R::medic, false, 0, 0, .1f) > p::suits(R::medic, false, 0, 0, .9f));
        assert(p::suits(R::mg, false, 0, 0, .9f) > p::suits(R::mg, false, 0, 0, .1f));
    }

    std::puts("Defend position: marker scan and post policy fixtures passed.");
    return 0;
}
