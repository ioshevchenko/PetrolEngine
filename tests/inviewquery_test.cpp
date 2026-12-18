// Port of World:in_view_with_options — a bounded distance + 6-plane view-frustum gate.
// Contract:
//   distance = max(0, (min over cameras of |point - camera_pos|) - radius)
//   visible  = distance < near OR (distance < far AND the SPHERE (point, radius) intersects some
//              camera's real aspect/FOV-corrected frustum)
// The middle argument is that RADIUS. It was previously believed to be a dead `fovDeg` slot, and
// these tests passed 110 into it while asserting it made no difference — which is why they had to
// change: at 110 it shifts every distance by 110 and inflates the frustum by the same amount.
// Engine convention: +Y is forward, identity rotation looks down +Y.
#include "test_main.hpp"

#include <cmath>
#include <vector>

#include "world/InViewQuery.hpp"
#include "render/Camera.hpp"

using core::math::Vector3;
using core::math::Quaternion;

namespace {
    render::Camera camAt(Vector3 pos, Quaternion rot) {
        render::Camera c;
        c.setPosition(pos);
        c.setRotation(rot);
        c.setFov(75.f);          // aspect defaults to 4/3, widthMultiplier to 1
        return c;
    }
    bool nearf(float a, float b, float eps = 1.f) { return std::fabs(a - b) <= eps; }
}

TEST_CASE(inview_point_in_front_within_range_is_visible) {
    auto cam = camAt(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1));   // looking down +Y
    std::vector<render::Camera*> cams{ &cam };
    const auto r = core::inViewWithOptions(cams, Vector3(0, 500, 0), 0.f, 0.f, 18000.f);
    CHECK(r.visible);
    CHECK(nearf(r.distance, 500.f));
}

TEST_CASE(inview_point_behind_camera_is_not_visible) {
    auto cam = camAt(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1));
    std::vector<render::Camera*> cams{ &cam };
    CHECK(!core::inViewWithOptions(cams, Vector3(0, -500, 0), 0.f, 0.f, 18000.f).visible);
}

TEST_CASE(inview_point_beyond_max_range_is_not_visible) {
    auto cam = camAt(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1));
    std::vector<render::Camera*> cams{ &cam };
    const auto r = core::inViewWithOptions(cams, Vector3(0, 50000, 0), 0.f, 0.f, 18000.f);
    CHECK(!r.visible);
    CHECK(nearf(r.distance, 50000.f, 2.f));   // distance still populated
}

TEST_CASE(inview_point_within_min_range_is_visible_regardless_of_angle) {
    auto cam = camAt(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1));
    std::vector<render::Camera*> cams{ &cam };
    // behind the camera, but inside minRange => the near-band bypass makes it visible
    CHECK(core::inViewWithOptions(cams, Vector3(0, -10, 0), 100.f, 0.f, 18000.f).visible);
}

TEST_CASE(inview_no_cameras_is_not_visible) {
    std::vector<render::Camera*> cams{};
    const auto r = core::inViewWithOptions(cams, Vector3(0, 500, 0), 0.f, 0.f, 18000.f);
    CHECK(!r.visible);
    CHECK(nearf(r.distance, 0.f, 0.001f));
}

TEST_CASE(inview_point_far_to_the_side_is_outside_the_frustum) {
    // In front along +Y a little, but way off to the right (9000,500 => 86.8 deg off-axis): far
    // outside the horizontal frustum bound. NOTE: 86.8 deg is outside a 110-deg cone too, so this
    // does NOT discriminate a cone impl from a frustum impl -- it is just a far-lateral check.
    // The test that actually establishes "fovDeg is ignored / the gate is the frustum, not a cone"
    // is inview_fovdeg_argument_is_ignored below.
    auto cam = camAt(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1));
    std::vector<render::Camera*> cams{ &cam };
    CHECK(!core::inViewWithOptions(cams, Vector3(9000, 500, 0), 0.f, 0.f, 18000.f).visible);
}

TEST_CASE(inview_radius_is_subtracted_from_the_reported_distance) {
    // The distance is computed as `best >= radius ? best - radius : 0`, and BOTH range
    // comparisons read that reduced value.
    auto cam = camAt(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1));
    std::vector<render::Camera*> cams{ &cam };
    const Vector3 p(0, 500, 0);
    CHECK(nearf(core::inViewWithOptions(cams, p, 0.f, 110.f, 18000.f).distance, 390.f));
    // Clamped at zero, never negative, when the radius swallows the whole distance.
    CHECK(nearf(core::inViewWithOptions(cams, p, 0.f, 600.f, 18000.f).distance, 0.f, 0.001f));
}

TEST_CASE(inview_radius_makes_the_frustum_test_a_sphere_test) {
    // The half of the radius that actually changes what the game does. With fov 75 and aspect 4/3,
    // the horizontal half-angle tangent is tan(37.5 deg) ~ 0.7673, so at 500 units ahead the
    // frustum's right edge sits at x ~ 383.7. A point at x = 400 is just outside it.
    auto cam = camAt(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1));
    std::vector<render::Camera*> cams{ &cam };
    const Vector3 justOutside(400, 500, 0);
    CHECK(!core::inViewWithOptions(cams, justOutside, 0.f, 0.f,  18000.f).visible);
    CHECK( core::inViewWithOptions(cams, justOutside, 0.f, 20.f, 18000.f).visible);
    // This is exactly the shipped EnemyManager call shape — in_view_with_options(pos, 0, 120,
    // 18000) — so with a point-only test that unit would have been culled at the screen edge.
    CHECK(core::inViewWithOptions(cams, justOutside, 0.f, 120.f, 18000.f).visible);
}

TEST_CASE(inview_visible_to_second_camera_distance_is_to_nearer_camera) {
    // cam1 is nearer to the point but faces away (does not see it); cam2 is farther but sees it.
    auto cam1 = camAt(Vector3(0, -550, 0), Quaternion(0, 0, 1, 0));  // 180 deg about Z -> forward = -Y
    auto cam2 = camAt(Vector3(0, -600, 0), Quaternion(0, 0, 0, 1));  // forward = +Y
    std::vector<render::Camera*> cams{ &cam1, &cam2 };
    const auto r = core::inViewWithOptions(cams, Vector3(0, -500, 0), 0.f, 0.f, 18000.f);
    CHECK(r.visible);                       // cam2 sees it
    CHECK(nearf(r.distance, 50.f));         // min-over-cameras distance = cam1 (the nearer)
}
