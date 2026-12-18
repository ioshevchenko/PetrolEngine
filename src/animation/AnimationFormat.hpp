#ifndef PETROLENGINE_ANIMATION_FORMAT_HPP
#define PETROLENGINE_ANIMATION_FORMAT_HPP

#include "AnimationTypes.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace animation {

inline constexpr uint32_t kEngineFormatVersion = 1;
inline constexpr uint8_t kEngineFormatMagic[8] = {'P', 'T', 'R', 'A', 'N', 'I', 'M', '!'};

enum class FormatError {
    Ok = 0,
    BadMagic,
    Truncated,
    UnsupportedVersion,
    ChecksumMismatch,
    Bounds,
    InvalidData,
    InvalidStringIndex,
    TooLarge,
};

const char* formatErrorString(FormatError error);

struct ReadResult {
    FormatError error = FormatError::Ok;
    AnimationFile file;
    std::string message;

    [[nodiscard]] bool ok() const { return error == FormatError::Ok; }
};

// Writes a complete engine animation container. Returns an empty vector if the
// document cannot be represented (for example, counts that do not fit u32).
std::vector<uint8_t> writeAnimationFile(const AnimationFile& file);

// Convenience wrapper for the common clip-only case.
std::vector<uint8_t> writeAnimationClip(const AnimationClip& clip);

// Parses and strictly validates an engine animation container. Never reads
// outside the supplied span.
ReadResult readAnimationFile(std::span<const uint8_t> bytes);

// Returns whether the bytes start with (or are a prefix of) the engine magic.
bool isEngineFormatMagic(std::span<const uint8_t> bytes);

} // namespace animation

#endif
