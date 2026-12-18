#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace core {
    struct GameProfile {
        std::string id;
        std::string displayName;
        std::string runtimeId;
        std::uint32_t steamAppId = 0;
        std::vector<std::string> requiredMounts;
        std::vector<std::string> optionalMounts;
    };
}
