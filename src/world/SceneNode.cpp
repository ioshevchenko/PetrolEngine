#include "SceneNode.hpp"
#include <algorithm>
#include <cstdio>

SceneNode::SceneNode(
    const core::Idstring &m_name,
    const core::math::Vector3 &m_position,
    const core::math::Quaternion &m_rotation
) : m_name(m_name),
    m_position(m_position),
    m_rotation(m_rotation) {
}

core::math::Vector3 SceneNode::getPosition() const {
    if (m_parent) {
        return m_parent->getRotation().rotate(m_position) + m_parent->getPosition();
    }
    return m_position;
}

core::math::Vector3 SceneNode::getLocalPosition() const {
    return m_position;
}

// The parent chain is composed for BOTH position and rotation. Tested directly: dropping the
// parent's rotation while keeping its translation turned every unit in the level and left the
// lockers facing the wall, so this composition is required and matches the original engine
// (world = local x parentWorld). See the engine notes.
core::math::Quaternion SceneNode::getRotation() const {
    if (m_parent) return m_parent->getRotation() * m_rotation;
    return m_rotation;
}

core::math::Quaternion SceneNode::getLocalRotation() const {
    return m_rotation;
}

void SceneNode::setPosition(const core::math::Vector3 pos) {
    m_position = pos;
}

void SceneNode::setRotation(const core::math::Quaternion rot) {
    m_rotation = rot;
}

void SceneNode::addChild(std::unique_ptr<SceneNode> child) {
    child->m_parent = this;
    m_children.push_back(std::move(child));
}

void SceneNode::setParent(SceneNode *newParent) {
    m_parent = newParent;
}

SceneNode *SceneNode::alignBranchTo(SceneNode *target, SceneNode *ownerRoot) {
    if (!target || !ownerRoot || this == ownerRoot) return nullptr;

    SceneNode *branchRoot = this;
    while (branchRoot->m_parent && branchRoot->m_parent != ownerRoot)
        branchRoot = branchRoot->m_parent;
    if (branchRoot->m_parent != ownerRoot) return nullptr;

    // Transform from branchRoot to the requested locator, measured before reparenting.
    const core::math::Quaternion rootWorldRot = branchRoot->getRotation();
    const core::math::Quaternion locatorFromRootRot = rootWorldRot.inverse() * getRotation();
    const core::math::Vector3 locatorFromRootPos =
        rootWorldRot.inverse().rotate(getPosition() - branchRoot->getPosition());

    // target * branchLocal * locatorFromRoot == target, hence branchLocal = inverse(locatorFromRoot).
    const core::math::Quaternion branchLocalRot = locatorFromRootRot.inverse();
    const core::math::Vector3 branchLocalPos = branchLocalRot.rotate(-locatorFromRootPos);
    branchRoot->m_parent = target;
    branchRoot->m_rotation = branchLocalRot;
    branchRoot->m_position = branchLocalPos;
    return branchRoot;
}

bool SceneNode::setRotationThroughLocator(SceneNode *locator,
                                         const core::math::Quaternion& worldRotation) {
    return locator && setWorldTransformThroughLocator(locator, locator->getPosition(), worldRotation);
}

bool SceneNode::setWorldTransformThroughLocator(SceneNode *locator,
                                               const core::math::Vector3& worldPosition,
                                               const core::math::Quaternion& worldRotation) {
    if (!locator) return false;
    SceneNode* ancestor = locator;
    while (ancestor && ancestor != this) ancestor = ancestor->m_parent;
    if (ancestor != this) return false;

    const core::math::Quaternion oldRootRotation = getRotation();
    const core::math::Quaternion locatorLocalRotation =
        oldRootRotation.inverse() * locator->getRotation();
    const core::math::Vector3 locatorLocalPosition =
        oldRootRotation.inverse().rotate(locator->getPosition() - getPosition());
    const core::math::Quaternion newRootRotation =
        worldRotation * locatorLocalRotation.inverse();

    const core::math::Vector3 newRootPosition =
        worldPosition - newRootRotation.rotate(locatorLocalPosition);
    if (m_parent) {
        const core::math::Quaternion invParentRotation = m_parent->getRotation().inverse();
        setRotation(invParentRotation * newRootRotation);
        setPosition(invParentRotation.rotate(newRootPosition - m_parent->getPosition()));
    } else {
        setRotation(newRootRotation);
        setPosition(newRootPosition);
    }
    return true;
}

void SceneNode::setLocalBounds(const core::math::Vector3 &mn, const core::math::Vector3 &mx) {
    if (!m_hasBounds) {
        m_boundsMin = mn;
        m_boundsMax = mx;
        m_hasBounds = true;
        return;
    }
    m_boundsMin = core::math::Vector3(std::min(m_boundsMin.x, mn.x),
                                      std::min(m_boundsMin.y, mn.y),
                                      std::min(m_boundsMin.z, mn.z));
    m_boundsMax = core::math::Vector3(std::max(m_boundsMax.x, mx.x),
                                      std::max(m_boundsMax.y, mx.y),
                                      std::max(m_boundsMax.z, mx.z));
}

// Expand a running world-space AABB with this node's own local box (placed by
// the node's world transform) and recurse into children. Object-local boxes are
// axis-aligned in their own frame; transforming the 8 corners and re-bounding
// yields a world AABB — its extents are what the menu code reads via :size().
void SceneNode::accumulateWorldBounds(bool &any, core::math::Vector3 &wmin,
                                     core::math::Vector3 &wmax) const {
    if (m_hasBounds) {
        const core::math::Vector3 pos = getPosition();
        const core::math::Quaternion rot = getRotation();
        for (int i = 0; i < 8; ++i) {
            const core::math::Vector3 corner(
                (i & 1) ? m_boundsMax.x : m_boundsMin.x,
                (i & 2) ? m_boundsMax.y : m_boundsMin.y,
                (i & 4) ? m_boundsMax.z : m_boundsMin.z);
            const core::math::Vector3 w = pos + rot.rotate(corner);
            if (!any) {
                wmin = wmax = w;
                any = true;
            } else {
                wmin = core::math::Vector3(std::min(wmin.x, w.x), std::min(wmin.y, w.y), std::min(wmin.z, w.z));
                wmax = core::math::Vector3(std::max(wmax.x, w.x), std::max(wmax.y, w.y), std::max(wmax.z, w.z));
            }
        }
    }
    for (const auto &child : m_children)
        child->accumulateWorldBounds(any, wmin, wmax);
}

OOBB SceneNode::oobb() const {
    bool any = false;
    core::math::Vector3 wmin, wmax;
    accumulateWorldBounds(any, wmin, wmax);
    if (!any)
        return OOBB{getPosition(), core::math::Vector3(0, 0, 0)};
    return OOBB{(wmin + wmax) * 0.5f, wmax - wmin};
}

SceneNode* SceneNode::getObject(const core::Idstring &objectHash) const {
    if (m_name == objectHash)
        return const_cast<SceneNode*>(this);
    for (auto& child : m_children) {
        if (child->getName() == objectHash)
            return child.get();

        if (auto* found = child->getObject(objectHash))
            return found;
    }
    return nullptr;
}

core::Idstring SceneNode::getName() const {
    return m_name;
}
