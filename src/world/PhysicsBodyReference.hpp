#pragma once

#include "core/XmlReader.hpp"
#include <string>

namespace world {
inline std::string physicsBodyReferenceName(const core::xml::XmlNode& body) {
    // The original chooses the first object, including collision objects.
    // Its composed world frame is the reference for all shapes on this body.
    for (const auto& object : body) {
        if (object.name() == "object") return object.attribute("name");
    }
    return {};
}
}
