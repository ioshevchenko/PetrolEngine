#include "Color.hpp"

namespace core {
    Color::Color(float r, float g, float b, float a): r{r}, g{g}, b{b}, a{a} {
    }

    Color::Color(const std::string &hex) {
        std::string h = hex;
        if (h[0] == '#') h = h.substr(1);

        unsigned int val = std::stoul(h, nullptr, 16);

        if (h.size() == 6) {
            // "4ca6ff" → RGB
            r = (val >> 16 & 0xFF) / 255.0f;
            g = (val >> 8  & 0xFF) / 255.0f;
            b = (val         & 0xFF) / 255.0f;
            a = 1.0f;
        } else if (h.size() == 8) {
            // "FF4ca6ff" → ARGB
            a = ((val >> 24) & 0xFF) / 255.0f;
            r = ((val >> 16) & 0xFF) / 255.0f;
            g = ((val >> 8)  & 0xFF) / 255.0f;
            b = (val         & 0xFF) / 255.0f;
        }
    }

    const Color Color::s_black{0, 0, 0};
    const Color Color::s_green{0, 1, 0};
    const Color Color::s_white{1, 1, 1};
    const Color Color::s_red{1, 0, 0};
    const Color Color::s_yellow{1, 1, 0};
    const Color Color::s_blue{0, 0, 1};
    const Color Color::s_purple{0.5, 0, 0.5};

    Color Color::with_red(const float r) const {
        return Color{r, g, b, a};
    }

    Color Color::with_blue(const float b) const {
        return Color{r, g, b, a};
    }

    Color Color::with_green(const float g) const {
        return Color{r, g, b, a};
    }

    Color Color::with_alpha(const float a) const {
        return Color{r, g, b, a};
    }

    Color Color::operator/(float scalar) const {
        return {r / scalar, g / scalar, b / scalar, a / scalar};
    }

    Color Color::operator*(float scalar) const {
        return {r * scalar, g * scalar, b * scalar, a * scalar};
    }

    Color Color::operator+(const Color &other) const {
        return {r + other.r, g + other.g, b + other.b, a + other.a};
    }
}
