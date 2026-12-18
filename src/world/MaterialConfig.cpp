#include "world/MaterialConfig.hpp"

namespace core {
    MaterialConfigParser& materialConfigParser() {
        static MaterialConfigParser parser;
        return parser;
    }

    void setMaterialConfigParser(MaterialConfigParser parser) {
        materialConfigParser() = std::move(parser);
    }

    ResolvedMaterialMap parseMaterialConfig(uint64_t configPathHash) {
        auto& parser = materialConfigParser();
        if (!parser || configPathHash == 0) return {};
        return parser(configPathHash);
    }
} // namespace core
