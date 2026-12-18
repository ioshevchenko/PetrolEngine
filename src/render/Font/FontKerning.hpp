#ifndef PETROLENGINE_FONTKERNING_HPP
#define PETROLENGINE_FONTKERNING_HPP
#include <cstdint>

namespace render::font {
    struct FontKerning {
        int32_t char1;
        int32_t char2;
        uint8_t u1, u2, u3, u4;
    };
}

#endif