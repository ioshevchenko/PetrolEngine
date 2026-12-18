#include "Font.h"

#include <ranges>
#include <utility>

namespace render::font {
    Font::Font(const std::unordered_map<int32_t, RenderGlyph> &characters,
            const std::vector<FontKerning> &kerning,
            const int32_t line_height, const int32_t base, const int32_t render_line_height, std::string name)
            : m_characters(characters),
              m_kerning(kerning),
              m_line_height(line_height),
              m_base(base),
              m_render_line_height(render_line_height > 0 ? render_line_height : line_height),
              m_name(std::move(name)) {
    }

    const RenderGlyph* Font::getGlyph(int32_t codepoint) const {
        const auto it = m_characters.find(codepoint);
        return it != m_characters.end() ? &it->second : nullptr;
    }

    int32_t Font::getLineHeight() const {
        return m_line_height;
    }

    int32_t Font::getBase() const {
        return m_base;
    }

    int32_t Font::getRenderLineHeight() const {
        return m_render_line_height;
    }

    int32_t Font::getGlyphCount() const {
        return m_characters.size();
    }

    const std::string & Font::getName() const {
        return m_name;
    }

    void Font::merge(const Font& other) {
        for (const auto& [code, glyph] : other.m_characters) {
            m_characters.try_emplace(code, glyph);
        }
    }

    void Font::setTexturePath(const std::string& path) {
        for (auto &glyph: m_characters | std::views::values) {
            glyph.texturePath = path;
        }
    }

    core::math::Vector3 Font::measureText(const std::string &text, float scale) const {
        float maxWidth = 0.0f;
        float lineWidth = 0.0f;
        int lines = 1;

        size_t i = 0;
        while (i < text.size()) {
            int32_t cp;

            if (const uint8_t c = text[i]; c < 0x80) {
                cp = c; i += 1;
            } else if (c < 0xE0) {
                cp = (c & 0x1F) << 6 | (text[i+1] & 0x3F);
                i += 2;
            } else if (c < 0xF0) {
                cp = (c & 0x0F) << 12 | (text[i+1] & 0x3F) << 6 | (text[i+2] & 0x3F);
                i += 3;
            } else {
                cp = (c & 0x07) << 18 | (text[i+1] & 0x3F) << 12 | (text[i+2] & 0x3F) << 6 | (text[i+3] & 0x3F);
                i += 4;
            }

            if (cp == '\n') {
                if (lineWidth > maxWidth) maxWidth = lineWidth;
                lineWidth = 0.0f;
                ++lines;
                continue;
            }

            const auto glyph = getGlyph(cp);
            if (!glyph) continue;

            lineWidth += glyph->xAdvance;
        }

        if (lineWidth > maxWidth) maxWidth = lineWidth;
        float height = static_cast<float>(m_line_height) * static_cast<float>(lines);

        return {maxWidth * scale, height * scale, 0};
    }
}
