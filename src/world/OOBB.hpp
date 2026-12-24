#ifndef PETROLENGINE_OOBB_HPP
#define PETROLENGINE_OOBB_HPP
#include "core/Math/Quaternion.hpp"
#include <algorithm>
#include <cmath>

// Object-oriented bounding box result returned by SceneNode:oobb()/Unit:oobb().
// The box extents (size) are taken in the object's local frame so they stay
// invariant under rotation, while the center is expressed in world space — this
// matches how Lua menu code uses it (max dimension to scale the preview, center
// to offset it). A degenerate box (no geometry) reports zero size.
struct OOBB {
    core::math::Vector3 mCenter;
    core::math::Vector3 mSize;
    core::math::Quaternion mRotation;

    [[nodiscard]] core::math::Vector3 center() const { return mCenter; }
    [[nodiscard]] core::math::Vector3 size() const { return mSize; }
    [[nodiscard]] core::math::Vector3 min() const { return mCenter - worldHalfExtents(); }
    [[nodiscard]] core::math::Vector3 max() const { return mCenter + worldHalfExtents(); }
    [[nodiscard]] float radius() const { return mSize.length() * 0.5f; }

    [[nodiscard]] core::math::Vector3 x() const { return mRotation.rotate({mSize.x * 0.5f, 0.f, 0.f}); }
    [[nodiscard]] core::math::Vector3 y() const { return mRotation.rotate({0.f, mSize.y * 0.5f, 0.f}); }
    [[nodiscard]] core::math::Vector3 z() const { return mRotation.rotate({0.f, 0.f, mSize.z * 0.5f}); }

    void grow(float distance) {
        const float delta = 2.f * distance;
        mSize = mSize + core::math::Vector3(delta, delta, delta);
    }

    void shrink(float distance) {
        const float delta = 2.f * distance;
        mSize = {std::max(0.f, mSize.x - delta), std::max(0.f, mSize.y - delta),
                 std::max(0.f, mSize.z - delta)};
    }

    [[nodiscard]] bool pointInside(const core::math::Vector3& point) const {
        const auto local = mRotation.inverse().rotate(point - mCenter);
        return std::abs(local.x) <= mSize.x * 0.5f &&
               std::abs(local.y) <= mSize.y * 0.5f &&
               std::abs(local.z) <= mSize.z * 0.5f;
    }

private:
    [[nodiscard]] core::math::Vector3 worldHalfExtents() const {
        const auto a = x(), b = y(), c = z();
        return {std::abs(a.x) + std::abs(b.x) + std::abs(c.x),
                std::abs(a.y) + std::abs(b.y) + std::abs(c.y),
                std::abs(a.z) + std::abs(b.z) + std::abs(c.z)};
    }
};

#endif
