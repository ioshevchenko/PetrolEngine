#ifndef PETROLENGINE_FONT_H
#define PETROLENGINE_FONT_H
#include <string>
#include <unordered_map>
#include <vector>

#include "FontGlyph.hpp"
#include "FontKerning.hpp"
#include "core/Math/Vector3.hpp"

namespace render::font {
    class Font {
    public:
        Font(const std::unordered_map<int32_t, RenderGlyph> &characters,
             const std::vector<FontKerning> &kerning,
             int32_t line_height, int32_t base, int32_t render_line_height, std::string name);

        [[nodiscard]] const RenderGlyph *getGlyph(int32_t codepoint) const;

        [[nodiscard]] int32_t getLineHeight() const;

        [[nodiscard]] int32_t getBase() const;
        [[nodiscard]] int32_t getRenderLineHeight() const;
        [[nodiscard]] int32_t getGlyphCount() const;

        const std::string &getName() const;

        // Добавляет глифы из other, не перезаписывая уже существующие
        void merge(const Font& other);

        // Проставляет texturePath во всех глифах
        void setTexturePath(const std::string& path);
        core::math::Vector3 measureText(const std::string& text, float scale = 1.0f) const;

    private:
        std::unordered_map<int32_t, RenderGlyph> m_characters;
        std::vector<FontKerning> m_kerning;
        int32_t m_line_height, m_base, m_render_line_height;
        std::string m_name;
    };
}

#endif
