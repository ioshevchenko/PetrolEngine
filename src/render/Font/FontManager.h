#ifndef PETROLENGINE_FONTMANAGER_H
#define PETROLENGINE_FONTMANAGER_H
#include <memory>
#include <span>
#include <string>
#include <unordered_map>

#include "Font.h"
#include "core/AutoCreatedSingleton.hpp"

namespace render {
    class IRenderer;
}

namespace render::font {
    class FontManager: public core::AutoCreatedSingleton<FontManager> {
        std::unordered_map<std::string, std::unique_ptr<Font>> m_cache;
        render::IRenderer* m_renderer = nullptr;
        public:
        void setRenderer(render::IRenderer* renderer) { m_renderer = renderer; }

        Font *loadSingleFont(const std::string &name);

        Font* loadMergedFont(const std::string& name, std::span<const uint8_t> data);

        Font* getFont(const std::string& name, int size);

        void clear() { m_cache.clear(); }
    };
}

#endif