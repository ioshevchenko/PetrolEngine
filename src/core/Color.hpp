#ifndef PETROLENGINE_COLOR_HPP
#define PETROLENGINE_COLOR_HPP
#include <string>

#if defined(_WIN32)
#if defined(PETROLENGINE_CORE_BUILDING)
#define PETROL_CORE_API __declspec(dllexport)
#else
#define PETROL_CORE_API __declspec(dllimport)
#endif
#else
#define PETROL_CORE_API
#endif

namespace core {
    class PETROL_CORE_API Color {
    public:
        float r, g, b, a = 1.0f;

        Color() : r(0), g(0), b(0), a(1.0f) {}
        Color(float r, float g, float b, float a = 1.0f);
        Color(const std::string& hex);

        static const Color s_black;
        static const Color s_green;
        static const Color s_white;
        static const Color s_red;
        static const Color s_yellow;
        static const Color s_blue;
        static const Color s_purple;

        [[nodiscard]] Color with_red(float r) const;
        [[nodiscard]] Color with_blue(float b) const;
        [[nodiscard]] Color with_green(float g) const;
        [[nodiscard]] Color with_alpha(float a) const;

        Color operator/(float scalar) const;
        Color operator*(float scalar) const;
        Color operator+(const Color &other) const;
    };
}

#endif