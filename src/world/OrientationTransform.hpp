#pragma once

#include "world/SceneNode.hpp"

namespace world {

inline core::math::Vector3 orientationWorldPosition(const SceneNode& root,
                                                     const SceneNode* orientation) {
    return orientation && orientation != &root ? orientation->getPosition() : root.getPosition();
}

inline core::math::Quaternion orientationWorldRotation(const SceneNode& root,
                                                        const SceneNode* orientation) {
    return orientation && orientation != &root ? orientation->getRotation() : root.getRotation();
}

inline bool setOrientationWorldPosition(SceneNode& root, SceneNode* orientation,
                                        const core::math::Vector3& worldPosition) {
    if (orientation && orientation != &root)
        return root.setWorldTransformThroughLocator(
            orientation, worldPosition, orientation->getRotation());
    root.setPosition(worldPosition);
    return true;
}

inline bool setOrientationWorldRotation(SceneNode& root, SceneNode* orientation,
                                        const core::math::Quaternion& worldRotation) {
    if (orientation && orientation != &root)
        return root.setRotationThroughLocator(orientation, worldRotation);
    root.setRotation(worldRotation);
    return true;
}

} // namespace world
