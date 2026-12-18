// Именованные цвета Color.red / Color.white / … приходят в Lua как есть и расходятся по
// всему игровому скрипту. Ошибка в одном канале не падает и не ловится компилятором —
// она просто красит UI не тем цветом (Color.red был {0,0,1}, из-за чего заклинившая дрель
// светилась синим). Поэтому значения закреплены тестом.
#include "test_main.hpp"
#include "core/Color.hpp"

#include <cmath>

using core::Color;

namespace {
    bool isColor(const Color &c, const float r, const float g, const float b, const float a = 1.f) {
        const float eps = 1e-4f;
        return std::fabs(c.r - r) < eps && std::fabs(c.g - g) < eps &&
               std::fabs(c.b - b) < eps && std::fabs(c.a - a) < eps;
    }
}

TEST_CASE(color_named_constants_are_the_colours_they_claim) {
    CHECK(isColor(Color::s_red, 1, 0, 0));
    CHECK(isColor(Color::s_green, 0, 1, 0));
    CHECK(isColor(Color::s_blue, 0, 0, 1));
    CHECK(isColor(Color::s_white, 1, 1, 1));
    CHECK(isColor(Color::s_black, 0, 0, 0));
    CHECK(isColor(Color::s_yellow, 1, 1, 0));
    CHECK(isColor(Color::s_purple, 0.5f, 0, 0.5f));
}

TEST_CASE(color_with_channel_replaces_only_that_channel) {
    const Color c{0.1f, 0.2f, 0.3f, 0.4f};
    CHECK(isColor(c.with_red(1.f), 1.f, 0.2f, 0.3f, 0.4f));
    CHECK(isColor(c.with_green(1.f), 0.1f, 1.f, 0.3f, 0.4f));
    CHECK(isColor(c.with_blue(1.f), 0.1f, 0.2f, 1.f, 0.4f));
    CHECK(isColor(c.with_alpha(1.f), 0.1f, 0.2f, 0.3f, 1.f));
}

TEST_CASE(color_hex_string_is_rgb_or_argb) {
    // 6 знаков — RGB, альфа единица; 8 знаков — ARGB (альфа первой).
    CHECK(isColor(Color("ff0000"), 1.f, 0.f, 0.f, 1.f));
    CHECK(isColor(Color("#00ff00"), 0.f, 1.f, 0.f, 1.f));
    CHECK(isColor(Color("800000ff"), 0.f, 0.f, 1.f, 128.f / 255.f));
}
