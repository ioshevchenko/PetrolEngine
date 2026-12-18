#pragma once

#include <filesystem>
#include <string>

namespace render::shader {
    struct ShaderRoot {
        std::string id;                  // "core", "diesel", "source", ...
        std::filesystem::path directory; // contains .slang files and optional shaders.json
    };
}
