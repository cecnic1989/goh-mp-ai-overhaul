// Recon area: the pure parts (area size, which places hide a man, the spread of the spots).
#include "../../mods/recon_area_module.hpp"
#include <cassert>
#include <cstdio>
#include <string_view>

namespace r = goh::recon_area;
namespace p = goh::recon_area::policy;

int main() {
    static_assert(p::radius_for(1) == 60.f && p::radius_for(2) == 60.f && p::radius_for(4) == 120.f &&
                  p::radius_for(20) == 160.f);
    static_assert(p::hides(9) == 3 && p::hides(10) == 3 && p::hides(11) == 3 && p::hides(12) == 2 && p::hides(6) == 1 &&
                  p::hides(7) == 1 && !p::hides(4) && !p::hides(5) && !p::hides(8) && !p::hides(1) && !p::hides(0));
    const p::Vec3 centre{100, 100, 0};
    // No cover at all: the men spread over the open ground, none closer than `apart`, all inside.
    {
        std::array<p::Spot, 8> out{};
        const unsigned made = p::spots(centre, 64, nullptr, 0, 8, 1, out.data());
        assert(made == 8);
        for (unsigned i = 0; i < made; ++i) {
            assert(!out[i].hidden && p::distance(out[i].at, centre) <= 64.f + 1e-3f);
            for (unsigned k = 0; k < i; ++k) assert(p::distance(out[i].at, out[k].at) >= p::apart);
        }
        // Spread: the men are far apart, not bunched in the middle.
        float least = 1e9f;
        for (unsigned i = 0; i < made; ++i)
            for (unsigned k = 0; k < i; ++k) least = std::min(least, p::distance(out[i].at, out[k].at));
        assert(least > 25.f);
    }
    static_assert(p::watches(9) && p::watches(12) && !p::watches(6) && !p::watches(7) && !p::watches(4));
    // Bushes are taken before open ground of about the same spread; a wall (kind 4) is no hiding place,
    // and a place behind something tall (6) is none to scout from.
    {
        const p::Place places[]{{{100, 100, 0}, 9}, {{140, 100, 0}, 10}, {{60, 100, 0}, 11}, {{100, 140, 0}, 12},
                                {{100, 60, 0}, 6}, {{120, 120, 0}, 4}};
        std::array<p::Spot, 5> out{};
        const unsigned made = p::spots(centre, 64, places, 6, 5, 1, out.data());
        assert(made == 5);
        unsigned hidden = 0;
        for (unsigned i = 0; i < made; ++i) {
            hidden += out[i].hidden;
            assert(!(out[i].at.x == 120 && out[i].at.y == 120));
            assert(!(out[i].at.x == 100 && out[i].at.y == 60));
        }
        assert(hidden >= 3);
        assert(out[0].hidden && out[0].at.x == 100 && out[0].at.y == 100); // the first: nearest the middle
    }
    // Two hiding places closer than `apart`: only one of them is used.
    {
        const p::Place places[]{{{100, 100, 0}, 9}, {{103, 100, 0}, 9}};
        std::array<p::Spot, 2> out{};
        const unsigned made = p::spots(centre, 25, places, 2, 2, 1, out.data());
        assert(made == 2 && out[0].hidden && !out[1].hidden);
    }
    // More men than the area has room for: as many as fit.
    {
        std::array<p::Spot, 32> out{};
        const unsigned made = p::spots(centre, 10, nullptr, 0, 32, 1, out.data());
        assert(made >= 1 && made < 32);
    }
    // The game's scale (20 units a metre): the spacing holds in metres.
    {
        std::array<p::Spot, 6> out{};
        const unsigned made = p::spots({0, 0, 0}, 40 * 20.f, nullptr, 0, 6, 20, out.data());
        assert(made == 6);
        for (unsigned i = 0; i < made; ++i)
            for (unsigned k = 0; k < i; ++k) assert(p::distance(out[i].at, out[k].at) >= p::apart * 20);
    }
    // A bush outside the area is not used.
    {
        const p::Place places[]{{{300, 100, 0}, 9}};
        std::array<p::Spot, 3> out{};
        const unsigned made = p::spots(centre, 30, places, 1, 3, 1, out.data());
        for (unsigned i = 0; i < made; ++i) assert(!out[i].hidden);
    }
    // The button's action name is the file mod's.
    assert(std::string_view(r::action_name) == "recon_area");
    std::puts("recon area: ok");
    return 0;
}
