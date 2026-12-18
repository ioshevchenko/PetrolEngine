#pragma once
#include "core/Math/Vector3.hpp"
#include "core/Math/Quaternion.hpp"

namespace render {

    class Camera {
        float mNearRange = 7.5f;
        float mFarRange = 200000.f;
        float mFov = 75.f;
        float mWidthMul = 1.f;
        // Camera default aspect ratio. The projection's vertical scale is
        // aspect_ratio*cot(fov/2); the 0.75 factor in CoreMath.width_mul (which feeds
        // width_multiplier) exactly cancels this 4/3, so the net frustum aspect equals
        // the render-target pixel aspect (undistorted). See renderWithCamera.
        float mAspectRatio = 4.f / 3.f;
        core::math::Vector3 mPos{0, 0, 0};
        core::math::Quaternion mRot{0, 0, 0, 1};

    public:
        void setNearRange(float v) { mNearRange = v; }
        void setFarRange(float v) { mFarRange = v; }
        void setFov(float v) { mFov = v; }
        float fov() const { return mFov; }
        float nearRange() const { return mNearRange; }
        float farRange() const { return mFarRange; }
        core::math::Vector3 position() const { return mPos; }
        core::math::Quaternion rotation() const { return mRot; }
        void setPosition(const core::math::Vector3& v) { mPos = v; }
        void setRotation(const core::math::Quaternion& r) { mRot = r; }
        void setWidthMultiplier(float v) { mWidthMul = v; }
        float widthMultiplier() const { return mWidthMul; }
        void setAspectRatio(float v) { mAspectRatio = v; }
        float aspectRatio() const { return mAspectRatio; }
        bool alive() const { return true; }
    };
}
