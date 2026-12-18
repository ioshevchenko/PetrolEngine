#ifndef PETROLENGINE_FONTCHARMAP_HPP
#define PETROLENGINE_FONTCHARMAP_HPP
#include <cstdint>

namespace render::font {
    struct FontCharMap {
        int32_t ASCIICode;
        int32_t ID;
    };
}

#endif