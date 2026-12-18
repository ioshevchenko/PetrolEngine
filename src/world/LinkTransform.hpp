#pragma once

#include <algorithm>
#include <vector>

#include "SceneNode.hpp"
#include "AttachmentTransform.hpp"

namespace world {

struct WorldPose {
    core::math::Vector3 position;
    core::math::Quaternion rotation;
};

inline WorldPose captureWorldPose(const SceneNode& n) {
    return {n.getPosition(), n.getRotation()};
}

inline AttachmentTransform identityAttachment() {
    return {core::math::Vector3(0.f, 0.f, 0.f), core::math::Quaternion()};
}

// Compose two local transforms in parent-to-child order: parentLocal then childLocal.
inline AttachmentTransform composeLocalAttachment(const AttachmentTransform& parentLocal,
                                                  const AttachmentTransform& childLocal) {
    return {
        parentLocal.position + parentLocal.rotation.rotate(childLocal.position),
        parentLocal.rotation * childLocal.rotation
    };
}

inline AttachmentTransform inverseAttachment(const AttachmentTransform& t) {
    const core::math::Quaternion inv = t.rotation.inverse();
    return {inv.rotate(t.position * -1.f), inv};
}

// Move `node` under `newParent` keeping its current world pose. `newParent` may be null.
inline void reparentPreservingWorld(SceneNode& node, SceneNode* newParent) {
    const WorldPose old = captureWorldPose(node);
    node.setParent(newParent);
    if (newParent) {
        const core::math::Quaternion inv = newParent->getRotation().inverse();
        node.setPosition(inv.rotate(old.position - newParent->getPosition()));
        node.setRotation((inv * old.rotation).normalized());
    } else {
        node.setPosition(old.position);
        node.setRotation(old.rotation);
    }
}

// Transform of `locator` relative to `branchRoot`'s local frame (local-chain product from the
// branch root down to the locator). Returns false if locator is not a descendant of branchRoot.
inline bool branchRelativeTransform(SceneNode& branchRoot, SceneNode& locator,
                                    AttachmentTransform& outRelative) {
    outRelative = identityAttachment();
    SceneNode* cur = &locator;
    while (cur != &branchRoot) {
        if (!cur || !cur->getParent()) return false;
        const AttachmentTransform local{cur->getLocalPosition(), cur->getLocalRotation()};
        outRelative = composeLocalAttachment(local, outRelative);
        cur = cur->getParent();
    }
    return true;
}

// First ancestor (including the locator itself) present in the unit's owned top-level model-root
// list. Unlike a parent walk stopping at the owning GameObject root, this still works after the branch
// has already been reparented under a parent bone.
inline SceneNode* findBranchRoot(SceneNode* locator,
                                const std::vector<SceneNode*>& modelRoots) {
    for (SceneNode* n = locator; n; n = n->getParent()) {
        if (std::find(modelRoots.begin(), modelRoots.end(), n) != modelRoots.end()) return n;
    }
    return nullptr;
}

// Linked public transform setters write the orientation object relative to its ACTUAL
// current parent (which may be a parent bone after link), not through the stale GameObject root.
inline void setObjectWorldPosition(SceneNode& n, const core::math::Vector3& worldPos) {
    if (SceneNode* p = n.getParent())
        n.setPosition(p->getRotation().inverse().rotate(worldPos - p->getPosition()));
    else
        n.setPosition(worldPos);
}

inline void setObjectWorldRotation(SceneNode& n, const core::math::Quaternion& worldRot) {
    if (SceneNode* p = n.getParent())
        n.setRotation((p->getRotation().inverse() * worldRot).normalized());
    else
        n.setRotation(worldRot);
}

} // namespace world
