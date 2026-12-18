#ifndef PETROLENGINE_FONTGLYPH_HPP
#define PETROLENGINE_FONTGLYPH_HPP
#include <cstdint>
#include <string>

namespace render::font {
    // POD-структура для бинарного чтения из .font файла (10 байт)
    struct FontGlyph {
        int8_t u1;
        uint8_t w;
        uint8_t h;
        uint8_t xAdvance;
        int8_t xOffset;
        int8_t yOffset;
        int16_t x;
        int16_t y;
    };

    // Расширенная структура для рендеринга — содержит путь к атласу и его размеры
    struct RenderGlyph {
        uint8_t w;
        uint8_t h;
        uint8_t xAdvance;
        int8_t xOffset;
        int8_t yOffset;
        int16_t x;
        int16_t y;
        std::string texturePath;    // путь к атласу этого глифа
        uint32_t textureWidth;      // ширина атласа (для UV)
        uint32_t textureHeight;     // высота атласа (для UV)

        RenderGlyph() = default;

        // Конструирует из FontGlyph + информация об атласе
        RenderGlyph(const FontGlyph& g, const std::string& path, uint32_t texW, uint32_t texH)
            : w(g.w), h(g.h), xAdvance(g.xAdvance), xOffset(g.xOffset), yOffset(g.yOffset),
              x(g.x), y(g.y), texturePath(path), textureWidth(texW), textureHeight(texH) {}
    };
}

#endif