#pragma once
#include <vector>

#include "core/Math/Vector3.hpp"

namespace render { class Camera; }

namespace core {

    // Result of World:in_view_with_options.
    struct InViewResult {
        bool  visible  = false;
        float distance = 0.f;   // min Euclidean distance point -> any camera (0 if no cameras)
    };

    // Store backing World:in_view / World:set_in_view_options.
    struct InViewOptions {
        float minRange = 0.f;         // set_in_view_options 'near'
        float radius   = 0.f;         // set_in_view_options 'mid' — see inViewWithOptions
        float maxRange = 14848.f;     // set_in_view_options default 'far' == 0x46680000
    };

    // Port of `World:in_view_with_options(point, near, mid, far)`. Contract:
    //   distance = max(0, (min over cameras of |point - camera_pos|) - radius)
    //   visible  = distance < minRange
    //           OR (distance < maxRange AND the SPHERE (point, radius) intersects SOME camera's
    //               6-plane view frustum)
    //
    // `radius` is the middle argument. It was previously recorded as a dead `fovDeg` slot and
    // ignored, which is wrong: it is passed to BOTH helpers — one subtracts it from the measured
    // distance and clamps at 0, and the other adds it to every plane's signed distance, making
    // the frustum test a sphere test rather than a point test. The shipped caller is
    // EnemyManager's graphics-LOD pass, `in_view_with_options(Scene, com[i], 0, 120, 18000)`, so
    // the real radius is 120 units: a point-only test culls units at the edge of the screen that
    // the original keeps visible.
    InViewResult inViewWithOptions(const std::vector<render::Camera*>& cameras,
                                   const core::math::Vector3& point,
                                   float minRange, float radius, float maxRange);

}
