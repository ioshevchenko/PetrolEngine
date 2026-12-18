#include "test_main.hpp"

#include "animation/AnimationLoader.hpp"
#include "render/Font/FontLoader.hpp"
#include "render/Model/ModelLoader.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

constexpr uint8_t kLowMarker = 0xE0;
constexpr uint8_t kHighMarker = 0xE1;

std::optional<render::model::ModelAsset> highModelDecoder(std::span<const uint8_t> data) {
    if (data.empty() || data[0] != kHighMarker) return std::nullopt;
    render::model::ModelAsset asset;
    asset.headers.resize(2);
    return asset;
}

std::optional<render::model::ModelAsset> lowModelDecoder(std::span<const uint8_t> data) {
    if (data.empty() || (data[0] != kHighMarker && data[0] != kLowMarker)) return std::nullopt;
    render::model::ModelAsset asset;
    asset.headers.resize(1);
    return asset;
}

animation::DecodeResult highAnimationDecoder(std::span<const uint8_t> data) {
    animation::DecodeResult result;
    if (!data.empty() && data[0] == kHighMarker) {
        result.status = animation::DecodeStatus::Ok;
        result.clip.name = "high";
        return result;
    }
    result.status = animation::DecodeStatus::NotRecognized;
    return result;
}

animation::DecodeResult lowAnimationDecoder(std::span<const uint8_t> data) {
    animation::DecodeResult result;
    if (!data.empty() && (data[0] == kHighMarker || data[0] == kLowMarker)) {
        result.status = animation::DecodeStatus::Ok;
        result.clip.name = "low";
        return result;
    }
    result.status = animation::DecodeStatus::NotRecognized;
    return result;
}

std::optional<render::font::Font> makeFont(const char* name) {
    return render::font::Font({}, {}, 16, 0, 16, name);
}

std::optional<render::font::Font> highFontDecoder(std::span<const uint8_t> data) {
    if (data.empty() || data[0] != kHighMarker) return std::nullopt;
    return makeFont("high");
}

std::optional<render::font::Font> lowFontDecoder(std::span<const uint8_t> data) {
    if (data.empty() || (data[0] != kHighMarker && data[0] != kLowMarker)) return std::nullopt;
    return makeFont("low");
}

} // namespace

TEST_CASE(model_decoder_chain_priority_fallback_and_unregister) {
    render::model::unregisterModelDecoder("test_model_high");
    render::model::unregisterModelDecoder("test_model_low");
    render::model::registerModelDecoder("test_model_low", &lowModelDecoder, 0);
    render::model::registerModelDecoder("test_model_high", &highModelDecoder, 10);

    const std::array<uint8_t, 4> lowBytes{kLowMarker, 0, 0, 0};
    const std::array<uint8_t, 4> bothBytes{kHighMarker, 0, 0, 0};

    // Highest priority rejects the bytes, so the next decoder handles them.
    const auto fallback = render::model::decodeModelBytes(lowBytes);
    CHECK(fallback.has_value());
    if (fallback) CHECK_EQ(fallback->headers.size(), size_t(1));

    // Both accept the bytes; the higher-priority decoder wins.
    const auto priority = render::model::decodeModelBytes(bothBytes);
    CHECK(priority.has_value());
    if (priority) CHECK_EQ(priority->headers.size(), size_t(2));

    CHECK(render::model::unregisterModelDecoder("test_model_high"));
    const auto afterUnregister = render::model::decodeModelBytes(bothBytes);
    CHECK(afterUnregister.has_value());
    if (afterUnregister) CHECK_EQ(afterUnregister->headers.size(), size_t(1));

    CHECK(render::model::unregisterModelDecoder("test_model_low"));
    CHECK(!render::model::decodeModelBytes(bothBytes).has_value());
}

TEST_CASE(animation_decoder_chain_priority_fallback_and_unregister) {
    animation::unregisterAnimationDecoder("test_animation_high");
    animation::unregisterAnimationDecoder("test_animation_low");
    animation::registerAnimationDecoder("test_animation_low", &lowAnimationDecoder, 0);
    animation::registerAnimationDecoder("test_animation_high", &highAnimationDecoder, 10);

    const std::array<uint8_t, 4> lowBytes{kLowMarker, 0, 0, 0};
    const std::array<uint8_t, 4> bothBytes{kHighMarker, 0, 0, 0};

    // High priority reports NotRecognized, so the next decoder runs.
    const auto fallback = animation::decodeAnimationBytes(lowBytes);
    CHECK(fallback.ok());
    CHECK_EQ(fallback.clip.name, std::string("low"));

    // Both decode successfully; higher priority wins.
    const auto priority = animation::decodeAnimationBytes(bothBytes);
    CHECK(priority.ok());
    CHECK_EQ(priority.clip.name, std::string("high"));

    CHECK(animation::unregisterAnimationDecoder("test_animation_high"));
    const auto afterUnregister = animation::decodeAnimationBytes(bothBytes);
    CHECK(afterUnregister.ok());
    CHECK_EQ(afterUnregister.clip.name, std::string("low"));

    CHECK(animation::unregisterAnimationDecoder("test_animation_low"));
    const auto none = animation::decodeAnimationBytes(bothBytes);
    CHECK(none.status == animation::DecodeStatus::NotRecognized);
}

TEST_CASE(font_decoder_chain_priority_fallback_and_unregister) {
    render::font::unregisterFontDecoder("test_font_high");
    render::font::unregisterFontDecoder("test_font_low");
    render::font::registerFontDecoder("test_font_low", &lowFontDecoder, 0);
    render::font::registerFontDecoder("test_font_high", &highFontDecoder, 10);

    const std::array<uint8_t, 1> lowBytes{kLowMarker};
    const std::array<uint8_t, 1> bothBytes{kHighMarker};

    // High priority rejects the bytes, so the next decoder runs.
    const auto fallback = render::font::parseFont(std::span<const uint8_t>(lowBytes));
    CHECK(fallback.has_value());
    if (fallback) CHECK_EQ(fallback->getName(), std::string("low"));

    // Both accept the bytes; higher priority wins.
    const auto priority = render::font::parseFont(std::span<const uint8_t>(bothBytes));
    CHECK(priority.has_value());
    if (priority) CHECK_EQ(priority->getName(), std::string("high"));

    CHECK(render::font::unregisterFontDecoder("test_font_high"));
    const auto afterUnregister = render::font::parseFont(std::span<const uint8_t>(bothBytes));
    CHECK(afterUnregister.has_value());
    if (afterUnregister) CHECK_EQ(afterUnregister->getName(), std::string("low"));

    CHECK(render::font::unregisterFontDecoder("test_font_low"));
    CHECK(!render::font::parseFont(std::span<const uint8_t>(bothBytes)).has_value());
}
