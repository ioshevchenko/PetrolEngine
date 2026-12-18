#pragma once

#include "SceneNode.hpp"

namespace world {

struct AttachmentTransform {
    core::math::Vector3 position;
    core::math::Quaternion rotation;
};

inline AttachmentTransform captureAttachmentTransform(const SceneNode& parent,
                                                       const SceneNode& child) {
    const core::math::Quaternion invParent = parent.getRotation().inverse();
    return {
        invParent.rotate(child.getPosition() - parent.getPosition()),
        invParent * child.getRotation()
    };
}

inline AttachmentTransform composeAttachmentTransform(const SceneNode& parent,
                                                       const AttachmentTransform& local) {
    const core::math::Quaternion parentRotation = parent.getRotation();
    return {
        parent.getPosition() + parentRotation.rotate(local.position),
        parentRotation * local.rotation
    };
}

} // namespace world
