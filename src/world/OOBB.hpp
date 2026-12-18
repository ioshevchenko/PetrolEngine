#ifndef PETROLENGINE_OOBB_HPP
#define PETROLENGINE_OOBB_HPP
#include "core/Math/Vector3.hpp"

// Object-oriented bounding box result returned by SceneNode:oobb()/Unit:oobb().
// The box extents (size) are taken in the object's local frame so they stay
// invariant under rotation, while the center is expressed in world space — this
// matches how Lua menu code uses it (max dimension to scale the preview, center
// to offset it). A degenerate box (no geometry) reports zero size.
struct OOBB {
    core::math::Vector3 mCenter;
    core::math::Vector3 mSize;

    [[nodiscard]] core::math::Vector3 center() const { return mCenter; }
    [[nodiscard]] core::math::Vector3 size() const { return mSize; }
    [[nodiscard]] core::math::Vector3 min() const { return mCenter - mSize * 0.5f; }
    [[nodiscard]] core::math::Vector3 max() const { return mCenter + mSize * 0.5f; }
    [[nodiscard]] float radius() const { return mSize.length() * 0.5f; }

    // Half-extent axis vectors: an oriented box exposes x()/y()/z() as its three axis vectors
    // scaled by the half extents. PetrolEngine's OOBB is a world-space AABB, so the axes are the
    // axis-aligned half sizes.
    [[nodiscard]] core::math::Vector3 x() const { return {mSize.x * 0.5f, 0.f, 0.f}; }
    [[nodiscard]] core::math::Vector3 y() const { return {0.f, mSize.y * 0.5f, 0.f}; }
    [[nodiscard]] core::math::Vector3 z() const { return {0.f, 0.f, mSize.z * 0.5f}; }
};

#endif
