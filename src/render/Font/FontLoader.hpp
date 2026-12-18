#ifndef PETROLENGINE_FONTLOADER_HPP
#define PETROLENGINE_FONTLOADER_HPP

#include <optional>
#include <span>
#include <string_view>

#include "Font.h"

namespace render::font {

// Importer seam: core owns the neutral Font type; external modules can register
// process-wide decoders for their binary formats.
// Decoders are tried in descending priority order; a decoder returns std::nullopt
// when the bytes do not belong to its format.
using FontDecoder = std::optional<Font> (*)(std::span<const uint8_t>);
using ExternalFontDecoder = FontDecoder;

// Registers (or replaces) a decoder under `id`. Higher priority is tried first.
void registerFontDecoder(std::string_view id, FontDecoder decoder, int priority = 0);

// Removes the decoder registered under `id`. Returns true when one was removed.
bool unregisterFontDecoder(std::string_view id);

// Decodes font bytes through the registered decoders in priority order. Returns
// std::nullopt when none accepts the bytes.
std::optional<Font> parseFont(std::span<const uint8_t> data);

} // namespace render::font

#endif
