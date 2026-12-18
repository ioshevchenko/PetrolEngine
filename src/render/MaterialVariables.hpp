#ifndef PETROLENGINE_MATERIALVARIABLES_HPP
#define PETROLENGINE_MATERIALVARIABLES_HPP

#include "core/XmlReader.hpp"

#include <cstdlib>
#include <string>
#include <string_view>

namespace render {
    inline bool isColorPassMaterialTemplate(const std::string& renderTemplate) {
        constexpr std::string_view shadowOnly = "shadow_caster_only";
        return renderTemplate.compare(0, shadowOnly.size(), shadowOnly) != 0
            || (renderTemplate.size() > shadowOnly.size()
                && renderTemplate[shadowOnly.size()] != ':');
    }

    inline float materialScalar(const core::xml::XmlNode& material,
                                const std::string& variableName,
                                float fallback) {
        for (const auto& child : material) {
            if (child.name() != "variable" || child.attribute("name") != variableName)
                continue;
            const std::string value = child.attribute("value");
            char* end = nullptr;
            const float parsed = std::strtof(value.c_str(), &end);
            if (!value.empty() && end == value.c_str() + value.size())
                return parsed;
        }
        return fallback;
    }
}

#endif
