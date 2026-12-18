#include "FontManager.h"

#include <cstdio>

#include "Font.h"
#include "FontLoader.hpp"
#include "pugixml.hpp"
#include "render/IRenderer.hpp"
#include "core/Manager/PackageManager.hpp"
#include "core/Math/Hash64.hpp"

namespace render::font {

    // Загружает обычный .font из бандла
    Font* FontManager::loadSingleFont(const std::string& name) {
        auto* pm = core::manager::PackageManager::instance();
        uint64_t pathHash = core::math::Hash64::hashString(name, 0);
        uint64_t extHash  = core::math::Hash64::hashString("font", 0);
        auto bytes = pm->read(pathHash, extHash);
        if (!bytes || bytes->empty()) return nullptr;

        auto font = parseFont(*bytes);
        if (!font) {
            std::printf("[font] '%s' — parse failed\n", name.c_str());
            return nullptr;
        }

        // Проставляем путь к атласу в каждом глифе —
        // чтобы drawText знал из какой текстуры рисовать каждый символ
        font->setTexturePath(name);

        // Загружаем DDS-текстуру атласа
        if (m_renderer) {
            m_renderer->loadTexture(name);
        }

        std::printf("[font] loaded '%s' (%s) glyphs=%d\n",
            name.c_str(), font->getName().c_str(), font->getGlyphCount());

        m_cache.emplace(name, std::make_unique<Font>(std::move(*font)));
        return m_cache[name].get();
    }

    // Загружает merged_font — XML со списком шрифтов, объединяет их глифы
    Font* FontManager::loadMergedFont(const std::string& name, std::span<const uint8_t> data) {
        pugi::xml_document doc;
        // pugixml принимает буфер — парсим XML
        pugi::xml_parse_result result = doc.load_buffer(data.data(), data.size());
        if (!result) {
            std::printf("[font] '%s' — XML parse failed: %s\n", name.c_str(), result.description());
            return nullptr;
        }

        pugi::xml_node root = doc.child("merged_font");
        if (!root) {
            std::printf("[font] '%s' — no <merged_font> root\n", name.c_str());
            return nullptr;
        }

        // Собираем первый шрифт как базу, остальные мержим в него
        Font* merged = nullptr;
        for (pugi::xml_node node : root.children("font")) {
            const char* fontName = node.attribute("name").as_string();
            if (!fontName[0]) continue;

            // Рекурсивный вызов — загрузит .font и закеширует
            Font* sub = getFont(fontName, 0);
            if (!sub) continue;

            if (!merged) {
                // Первый шрифт — копируем как базу для merged
                m_cache.emplace(name, std::make_unique<Font>(*sub));
                merged = m_cache[name].get();
            } else {
                // Остальные — добавляем недостающие глифы
                merged->merge(*sub);
            }
        }

        if (merged) {
            std::printf("[font] merged '%s' — total glyphs=%zu\n", name.c_str(), (size_t)merged->getGlyphCount());
        } else {
            std::printf("[font] merged '%s' — no fonts loaded\n", name.c_str());
        }

        return merged;
    }

    Font* FontManager::getFont(const std::string &name, int size) {
        // 1. Кеш
        auto it = m_cache.find(name);
        if (it != m_cache.end()) return it->second.get();

        auto* pm = core::manager::PackageManager::instance();
        uint64_t pathHash = core::math::Hash64::hashString(name, 0);

        // 2. Пробуем как обычный .font
        uint64_t fontExt = core::math::Hash64::hashString("font", 0);
        if (pm->has(pathHash, fontExt)) {
            return loadSingleFont(name);
        }

        // 3. Пробуем как merged_font (XML)
        uint64_t mergedExt = core::math::Hash64::hashString("merged_font", 0);
        auto bytes = pm->read(pathHash, mergedExt);
        if (bytes && !bytes->empty()) {
            return loadMergedFont(name, *bytes);
        }

        return nullptr;
    }
}
