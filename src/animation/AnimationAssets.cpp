#include "animation/AnimationAssets.hpp"

namespace animation {
    namespace {
        AnimationAssetDecoderTable g_decoderTable;
    }

    AnimationAssetDecoderTable& animationAssetDecoders() {
        return g_decoderTable;
    }

    void registerAnimationAssetDecoders(const AnimationAssetDecoderTable& table) {
        g_decoderTable = table;
    }

    bool decodeAnimationSubsetBytes(std::span<const uint8_t> bytes, AnimationSubsetAsset& out) {
        const auto& table = animationAssetDecoders();
        return table.decodeSubset && table.decodeSubset(bytes, out);
    }

    bool decodeAnimationDefinitionBytes(std::span<const uint8_t> bytes,
                                        AnimationDefinitionAsset& out) {
        const auto& table = animationAssetDecoders();
        return table.decodeDefinition && table.decodeDefinition(bytes, out);
    }

    bool decodeAnimationStatesBytes(std::span<const uint8_t> bytes, StateParseContext& context,
                                    const KeyTimebase* inheritedTimebase,
                                    ParsedStatesAsset& out) {
        const auto& table = animationAssetDecoders();
        return table.decodeStates && table.decodeStates(bytes, context, inheritedTimebase, out);
    }
} // namespace animation
