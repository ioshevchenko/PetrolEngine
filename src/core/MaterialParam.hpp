#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace core {
    // A named scalar/vector material parameter carried by a material asset. `components`
    // is 1..4 and values outside that range are zero. Shader descriptors map these names
    // to fields of a declared PerMaterial constant buffer.
    struct MaterialParamValue {
        std::string name;
        uint8_t components = 1;
        std::array<float, 4> values{0.f, 0.f, 0.f, 0.f};
    };
}
