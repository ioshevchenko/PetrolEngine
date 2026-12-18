#ifndef PETROLENGINE_ANIMATIONASSETSOURCE_HPP
#define PETROLENGINE_ANIMATIONASSETSOURCE_HPP

#include "AnimationTypes.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace animation {

// Semantic animation resources the state machine reads. A concrete source maps these onto the
// asset assembly's own path/extension conventions, so render does not depend on them.
enum class AnimationAssetKind {
    Definition,
    Subset,
    StateMachine,
    States,
    Clip,
};

// Injected resource-read seam for the animation state machine. Implementations may read from
// packages, an in-memory test fixture, or another asset layer.
class AnimationAssetSource {
public:
    virtual ~AnimationAssetSource() = default;
    virtual std::optional<std::vector<uint8_t>> read(uint64_t pathHash, AnimationAssetKind kind) = 0;
};

// Optional clip-resolution override. When unset, the state machine decodes Clip bytes read from
// the asset source and caches successful decodes.
using AnimationClipResolver = std::function<std::shared_ptr<const AnimationClip>(uint64_t pathHash)>;

} // namespace animation

#endif
