#ifndef PETROLENGINE_SCENENODE_HPP
#define PETROLENGINE_SCENENODE_HPP
#include <memory>
#include <vector>

#include "core/Idstring.hpp"
#include "core/Math/Vector3.hpp"
#include "core/Math/Quaternion.hpp"
#include "OOBB.hpp"

class SceneNode {
    core::Idstring m_name;
    core::math::Vector3 m_position;
    core::math::Quaternion m_rotation;
    std::vector<std::unique_ptr<SceneNode> > m_children = {};
    SceneNode *m_parent = nullptr;
    bool m_visible = true;
    bool m_enabled = true;

protected:
    // Axis-aligned bounds of this node's own geometry, in object-local space
    // (the space the mesh vertices live in). Set when a mesh is attached to the
    // node during unit build; m_hasBounds stays false for nodes that carry no
    // geometry (group/locator nodes), so oobb() can union only real geometry.
    bool m_hasBounds = false;
    core::math::Vector3 m_boundsMin;
    core::math::Vector3 m_boundsMax;

private:
    // Walk self + descendants, expanding a world-space AABB with each node's
    // local box placed by its world transform. Drives oobb().
    void accumulateWorldBounds(bool &any, core::math::Vector3 &wmin,
                               core::math::Vector3 &wmax) const;

public:
    SceneNode(
        const core::Idstring &m_name,
        const core::math::Vector3 &m_position,
        const core::math::Quaternion &m_rotation
    );

    core::math::Vector3 getPosition() const;
    core::math::Vector3 getLocalPosition() const;

    core::math::Quaternion getRotation() const;
    core::math::Quaternion getLocalRotation() const;

    void setPosition(core::math::Vector3 pos);

    void setRotation(core::math::Quaternion rot);

    void addChild(std::unique_ptr<SceneNode> child);

    // Reparent this node under a different parent (sets m_parent only,
    // no ownership transfer — the caller remains responsible for lifetime).
    void setParent(SceneNode *newParent);
    SceneNode *getParent() const { return m_parent; }

    // Three-object Unit:link primitive: move the topmost branch below ownerRoot under target and
    // choose its local transform so this locator coincides with target in world space. Returns the
    // reparented branch root, or nullptr when this object is not inside ownerRoot's hierarchy.
    SceneNode *alignBranchTo(SceneNode *target, SceneNode *ownerRoot);

    // Rotate this root so locator reaches the requested world rotation while its world position
    // stays fixed. Used by linked GameObject setters whose public transform is their orientation object.
    bool setRotationThroughLocator(SceneNode *locator,
                                   const core::math::Quaternion& worldRotation);
    bool setWorldTransformThroughLocator(SceneNode *locator,
                                         const core::math::Vector3& worldPosition,
                                         const core::math::Quaternion& worldRotation);

    SceneNode *getObject(const core::Idstring &objectHash) const;

    // Set this node's own geometry bounds (object-local space). Expands the
    // existing box if called more than once (a node may own several meshes).
    void setLocalBounds(const core::math::Vector3 &mn, const core::math::Vector3 &mx);

    // Oriented bounding box of this node and its descendants, in world space.
    // Virtual so GameObject can union its full mesh list (skinned meshes carry no node
    // and so aren't reachable through the child tree). Returns a zero-size box
    // centered on the node when no geometry is found.
    [[nodiscard]] virtual OOBB oobb() const;

    // Nodes are owned as unique_ptr<SceneNode> throughout the tree, and Light derives from
    // this class — without a virtual destructor, deleting a light through the base pointer
    // would be undefined behaviour.
    virtual ~SceneNode() = default;

    core::Idstring getName() const;

    const std::vector<std::unique_ptr<SceneNode>>& children() const { return m_children; }
    bool isVisible() const { return m_visible; }
    void setVisible(bool v) { m_visible = v; }
    bool isEnabled() const { return m_enabled; }
    void setEnabled(bool e) { m_enabled = e; }
};

#endif
