#pragma once

#include <filesystem>
#include <string>

namespace render::shader {
    struct ShaderRoot {
        std::string id;                  // "core" or a module id such as "source"
        std::filesystem::path directory; // contains .slang files and optional shaders.json
    };
}
