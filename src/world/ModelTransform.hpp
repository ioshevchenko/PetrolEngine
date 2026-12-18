#pragma once

#include "SceneNode.hpp"

namespace world {

struct ModelTransform {
    core::math::Vector3 position;
    core::math::Quaternion rotation;
};

// TransformSP exposes the concrete Model/SceneNode world matrix. Fall back to the
// owning GameObject plus the stored local transform only for meshes that have no corresponding node.
inline ModelTransform resolveModelTransform(const SceneNode* modelNode,
                                            const core::math::Vector3& unitPosition,
                                            const core::math::Quaternion& unitRotation,
                                            const core::math::Vector3& fallbackLocalPosition,
                                            const core::math::Quaternion& fallbackLocalRotation) {
    if (modelNode) return {modelNode->getPosition(), modelNode->getRotation()};
    return {
        unitPosition + unitRotation.rotate(fallbackLocalPosition),
        unitRotation * fallbackLocalRotation
    };
}

} // namespace world
