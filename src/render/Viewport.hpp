#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <unordered_set>
#include "Camera.hpp"
#include "core/Math/Quaternion.hpp"

namespace render {

    class PostProcessorEffect {
    public:
        void setVisibility(bool) {}
    };

    class Shaker {
        uint32_t m_nextId = 1;
        std::unordered_set<uint32_t> m_active;
    public:
        uint32_t play() {
            const uint32_t id = m_nextId++;
            m_active.insert(id);
            return id;
        }
        void stopImmediately(uint32_t id) { m_active.erase(id); }
        void stop() { m_active.clear(); }
        [[nodiscard]] bool isPlaying(uint32_t id) const { return m_active.contains(id); }
    };

    class CameraController {
        Camera* mCamera = nullptr;
        core::math::Vector3 mTarget{0, 0, 0};
        core::math::Vector3 mUp{0, 0, 1};

        void updateRotation() {
            if (!mCamera) return;
            auto dir = mTarget - mCamera->position();
            float len = std::sqrt(dir.x*dir.x + dir.y*dir.y + dir.z*dir.z);
            if (len < 1e-6f) return;
            mCamera->setRotation(core::math::Quaternion::lookAt(dir, mUp));
        }
    public:
        void setCamera(Camera* c) { mCamera = c; }
        Camera* camera() const { return mCamera; }
        void setTarget(const core::math::Vector3& t) {
            mTarget = t;
            updateRotation();
        }
        void setDefaultUp(const core::math::Vector3& u) {
            mUp = u;
            updateRotation();
        }
        void setCameraPosition(const core::math::Vector3& p) {
            if (mCamera) mCamera->setPosition(p);
            updateRotation();
        }
    };

    class Director {
        Shaker mShaker;
        Camera* mCamera = nullptr;
        std::function<void()> mUpdateCallback;

    public:
        Shaker* shaker() { return &mShaker; }
        CameraController* makeCamera();
        void setCamera(Camera* c) { mCamera = c; }
        void positionAs(Camera* c) {
            if (mCamera && c) {
                mCamera->setPosition(c->position());
                mCamera->setRotation(c->rotation());
            }
        }
        void setUpdateCameraVectors(const core::math::Vector3& pos,
                                     const core::math::Vector3& forward,
                                     const core::math::Vector3& up) {
            if (!mCamera) return;
            mCamera->setPosition(pos);
            mCamera->setRotation(core::math::Quaternion::lookAt(forward, up));
        }
        void setUpdateCallback(std::function<void()> cb) { mUpdateCallback = std::move(cb); }
        void removeUpdateCallback() { mUpdateCallback = nullptr; }
        void update() {
            if (mUpdateCallback) mUpdateCallback();
        }
    };

    class Viewport {
        Camera* mCamera = nullptr;
        Director mDirector;
        // Mirrors the engine's viewport active state: _ScriptViewport:set_active
        // forwards to set_LOD_active, and only really-active viewports render.
        bool mActive = false;

    public:
        Camera* camera() { return mCamera; }
        void setCamera(Camera* c) { mCamera = c; }
        Director* director() { return &mDirector; }
        void update() { mDirector.update(); }
        void render() {}
        void setLodActive(bool b) { mActive = b; }
        bool isActive() const { return mActive; }
        bool alive() const { return true; }
        void destroy() {}

        PostProcessorEffect* getPostProcessorEffect() { return nullptr; }
        PostProcessorEffect* setPostProcessorEffect();
    };
}
