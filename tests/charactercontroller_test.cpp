// Neutral physics::CharacterController tests (custom kinematic capsule controller).
#include "test_main.hpp"
#include "physics/CharacterController.hpp"
#include "physics/PhysicsWorld.hpp"
#include "core/Math/Quaternion.hpp"

#include <cmath>
#include <vector>

using core::math::Vector3;
using physics::BackFaceMode;
using physics::CharacterController;
using physics::CharacterControllerOptions;

namespace {
    constexpr float kDt = 1.f / 60.f;
    // Diesel's mover stops 1.1 cm short of the surface it sweeps against (start backoff 1.0,
    // resting skin 1.1); the feet-origin rest position is therefore 1.1 cm above the floor.
    constexpr float kRestGap = 1.1f;
    const Vector3 kGravity{0.f, 0.f, -981.f};
    bool near(float a, float b, float eps = 0.5f) { return std::fabs(a - b) <= eps; }

    physics::PhysicsWorld& phys() {
        auto& p = physics::PhysicsWorld::instance();
        if (!p.ready()) p.init();
        return p;
    }

    physics::BodyId addBox(const Vector3& half, const Vector3& pos,
                           const core::math::Quaternion& rot = core::math::Quaternion(),
                           physics::MotionType motion = physics::MotionType::Static,
                           physics::Layer layer = physics::Layer::NonMoving) {
        return phys().createBox(half, pos, rot, motion, layer);
    }

    physics::BodyId meshQuad(const Vector3& lo, const Vector3& hi, bool inverted) {
        const float verts[4 * 3] = {
            lo.x, lo.y, hi.z,   hi.x, lo.y, hi.z,
            hi.x, hi.y, hi.z,   lo.x, hi.y, hi.z,
        };
        uint32_t idx[6] = {0, 1, 2, 0, 2, 3};
        if (inverted) {
            idx[1] = 2; idx[2] = 1;
            idx[4] = 3; idx[5] = 2;
        }
        return phys().createMeshBody(verts, 4, idx, 6, {0.f, 0.f, 0.f},
                                     core::math::Quaternion(), physics::Layer::NonMoving);
    }

    void stepFrames(CharacterController& c, int frames, const Vector3& desired) {
        for (int i = 0; i < frames; ++i) c.step(kDt, desired, kGravity);
    }
}

TEST_CASE(character_controller_options_defaults_are_the_player_capsule) {
    CharacterControllerOptions o;
    CHECK(near(o.radius, 30.f, 1e-3f));
    CHECK(near(o.height, 165.f, 1e-3f));
    CHECK(near(o.maxFloorAngleDegrees, 70.f, 1e-3f));
    CHECK(o.backFaceMode == BackFaceMode::CollideWithBackFaces);
    CharacterController c(o);
    CHECK(near(c.radius(), 30.f, 1e-3f));
    CHECK(near(c.height(), 165.f, 1e-3f));
}

TEST_CASE(character_controller_lands_on_flat_floor_and_names_it) {
    addBox({500.f, 500.f, 10.f}, {0.f, 0.f, -10.f});
    CharacterController c;
    c.setPosition({0.f, 0.f, 60.f});
    stepFrames(c, 120, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(std::fabs(c.position().z) < 4.f);
    CHECK(c.groundBody() != physics::INVALID_BODY);
    const Vector3 n = c.groundNormal();
    CHECK(n.z > 0.99f);
    CHECK(near(n.length(), 1.f, 0.01f));

    // Jumping leaves the ground, then lands again.
    c.step(kDt, {0.f, 0.f, 470.f}, kGravity);
    CHECK(!c.grounded());
    CHECK(c.groundBody() == physics::INVALID_BODY);
    stepFrames(c, 120, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.groundBody() != physics::INVALID_BODY);
}

TEST_CASE(character_controller_walks_a_walkable_ramp_and_rejects_steep_one) {
    // Ramp at base 4000: 60-degree slope (walkable at 70 deg, unwalkable at 45 deg).
    const float deg = 3.14159265f / 180.f;
    addBox({150.f, 200.f, 10.f}, {300000.f, 0.f, 60.f},
           core::math::Quaternion({0.f, 1.f, 0.f}, 60.f * deg));
    addBox({600.f, 400.f, 10.f}, {300000.f, 0.f, -80.f}); // catch floor well below

    CharacterController c;
    c.setPosition({300000.f, 0.f, 120.f});
    for (int i = 0; i < 180; ++i) c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    CHECK(c.grounded());
    CHECK(c.position().z > 30.f);
    CHECK(std::fabs(c.groundNormal().z - 0.5f) < 0.08f);

    CharacterController strict;
    strict.setPosition({300000.f, 0.f, 120.f});
    strict.setMaxFloorAngleDegrees(45.f);
    for (int i = 0; i < 180; ++i) strict.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    CHECK(strict.position().z < c.position().z - 1.f);
}

TEST_CASE(character_controller_climbs_and_descends_stairs_without_jumping) {
    const float base = 310000.f;
    const float rise = 17.f;
    const float tread = 30.f;
    const float topZ = 3.f * rise;
    addBox({300.f, 300.f, 10.f}, {base - 160.f, 0.f, -10.f});
    for (int i = 0; i < 3; ++i) {
        const float top = rise * (i + 1);
        addBox({40.f, 200.f, top * 0.5f}, {base + 120.f + i * 80.f, 0.f, top * 0.5f});
    }
    addBox({300.f, 300.f, 10.f}, {base + 480.f, 0.f, topZ - 10.f});  // landing top

    CharacterController c;
    c.setPosition({base, 0.f, 0.f});
    stepFrames(c, 30, {0.f, 0.f, 0.f});
    CHECK(c.grounded());

    float lastZ = c.position().z;
    float maxDrop = 0.f;
    bool lostGround = false;
    for (int i = 0; i < 120; ++i) {
        c.step(kDt, {420.f, 0.f, 0.f}, kGravity);
        if (!c.grounded()) lostGround = true;
        const float z = c.position().z;
        if (lastZ - z > maxDrop) maxDrop = lastZ - z;
        lastZ = z;
        if (c.position().x > base + 360.f) break;
    }
    CHECK(c.position().x > base + 330.f);
    CHECK(c.position().z > 45.f);
    CHECK(maxDrop < 4.f);

    // Walk back down; must descend without being launched upward.
    float prevZ = c.position().z;
    float maxRise = 0.f;
    for (int i = 0; i < 120; ++i) {
        c.step(kDt, {-420.f, 0.f, 0.f}, kGravity);
        const float z = c.position().z;
        if (z - prevZ > maxRise) maxRise = z - prevZ;
        prevZ = z;
        if (c.position().x < base + 30.f) break;
    }
    CHECK(c.position().x < base + 80.f);
    CHECK(c.position().z < 25.f);
    CHECK(maxRise < 3.f);
    (void)lostGround;
}

TEST_CASE(character_controller_crouches_under_low_ceiling_and_keeps_feet) {
    const float base = 320000.f;
    addBox({800.f, 300.f, 10.f}, {base, 0.f, -10.f});
    // Underside at z = 85, x from base+200 .. base+600.
    addBox({200.f, 200.f, 20.f}, {base + 400.f, 0.f, 105.f});

    CharacterController c;
    c.setPosition({base, 0.f, 0.f});
    stepFrames(c, 20, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    const float feet = c.position().z;

    CHECK(c.setSize(30.f, 80.f));
    CHECK(near(c.height(), 80.f, 1e-3f));
    CHECK(near(c.position().z, feet, 0.5f));
    stepFrames(c, 10, {0.f, 0.f, 0.f});
    CHECK(near(c.position().z, feet, 1.f));

    for (int i = 0; i < 90; ++i) {
        c.step(kDt, {400.f, 0.f, 0.f}, kGravity);
        if (c.position().x > base + 420.f) break;
    }
    CHECK(c.position().x > base + 350.f);
    CHECK(c.grounded());

    // Standing up under the low slab must fail and preserve the duck size.
    CHECK(!c.setSize(30.f, 165.f));
    CHECK(near(c.height(), 80.f, 1e-3f));

    // Move clear of the slab, then standing succeeds with feet still on the floor.
    for (int i = 0; i < 90; ++i) {
        c.step(kDt, {400.f, 0.f, 0.f}, kGravity);
        if (c.position().x > base + 640.f) break;
    }
    CHECK(c.setSize(30.f, 165.f));
    CHECK(near(c.height(), 165.f, 1e-3f));
    stepFrames(c, 5, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(near(c.position().z, feet, 2.f));
}

TEST_CASE(character_controller_rides_a_moving_platform_only_when_flagged) {
    const float base = 330000.f;
    const physics::BodyId platform =
        addBox({300.f, 300.f, 10.f}, {base, 0.f, -10.f},
               core::math::Quaternion(), physics::MotionType::Kinematic,
               physics::Layer::NonMoving);
    CHECK(platform != physics::INVALID_BODY);
    phys().setBodyGivesStandingVelocity(platform, true);

    CharacterController c;
    c.setPosition({base, 0.f, 30.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.groundBody() == platform);

    const float startX = c.position().x;
    for (int i = 1; i <= 60; ++i) {
        Vector3 p;
        core::math::Quaternion r;
        phys().getBodyTransform(platform, p, r);
        phys().setBodyTransform(platform, {base + i * 4.f, 0.f, -10.f}, r);
        c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    }
    CHECK(c.grounded());
    CHECK(c.position().x - startX > 200.f);
    CHECK(c.surfaceVelocity().x > 150.f);

    // Clear the flag: platform no longer carries the character.
    phys().setBodyGivesStandingVelocity(platform, false);
    const float heldX = c.position().x;
    for (int i = 61; i <= 100; ++i) {
        Vector3 p;
        core::math::Quaternion r;
        phys().getBodyTransform(platform, p, r);
        phys().setBodyTransform(platform, {base + i * 4.f, 0.f, -10.f}, r);
        c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    }
    CHECK(std::fabs(c.position().x - heldX) < 4.f);
    CHECK(std::fabs(c.surfaceVelocity().x) < 1.f);
}

TEST_CASE(character_controller_collides_with_ccw_and_backface_meshes) {
    // CCW floor (normal +Z) at base 32000.
    const physics::BodyId ccw = meshQuad({340000.f, -400.f, 0.f}, {341000.f, 400.f, 0.f}, false);
    CHECK(ccw != physics::INVALID_BODY);
    CharacterController c;
    c.setPosition({340500.f, 0.f, 40.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(std::fabs(c.position().z) < 4.f);
    CHECK(c.groundNormal().z > 0.99f);

    // Inverted-winding (back-facing) floor at base 35000.
    const physics::BodyId back = meshQuad({350000.f, -400.f, 0.f}, {351000.f, 400.f, 0.f}, true);
    CHECK(back != physics::INVALID_BODY);
    CharacterController collide;
    collide.setPosition({350500.f, 0.f, 40.f});
    CHECK(collide.backFaceMode() == BackFaceMode::CollideWithBackFaces);
    stepFrames(collide, 90, {0.f, 0.f, 0.f});
    CHECK(collide.grounded());
    CHECK(std::fabs(collide.position().z) < 4.f);

    CharacterController ignore;
    ignore.setPosition({350500.f, 0.f, 40.f});
    ignore.setBackFaceMode(BackFaceMode::IgnoreBackFaces);
    CHECK(ignore.backFaceMode() == BackFaceMode::IgnoreBackFaces);
    stepFrames(ignore, 90, {0.f, 0.f, 0.f});
    CHECK(!ignore.grounded());
    CHECK(ignore.position().z < -50.f);
}

TEST_CASE(character_controller_respects_ignored_bodies_and_collision_mask) {
    const float base = 360000.f;
    const physics::BodyId floor = addBox({300.f, 300.f, 10.f}, {base, 0.f, -10.f});
    CharacterController c;
    c.setIgnoredBodies({floor});
    c.setPosition({base, 0.f, 30.f});
    stepFrames(c, 60, {0.f, 0.f, 0.f});
    CHECK(!c.grounded());
    CHECK(c.position().z < 0.f);

    CharacterController mask;
    mask.setCollisionMask(1u << 1); // Moving only, not the NonMoving floor
    mask.setPosition({base, 0.f, 30.f});
    stepFrames(mask, 60, {0.f, 0.f, 0.f});
    CHECK(!mask.grounded());
    CHECK(mask.position().z < 0.f);
}


TEST_CASE(character_controller_climbs_ramp_preserving_horizontal_speed_and_smooth_z) {
    const float base = 600000.f;
    const float deg = 3.14159265f / 180.f;
    const float angle = 35.f * deg;
    // Box rotated -35 deg about Y: top plane normal = (-sin, 0, cos), so z rises along +X.
    const core::math::Quaternion rot({0.f, 1.f, 0.f}, -angle);
    const Vector3 centre{base, 0.f, 80.f};
    addBox({400.f, 200.f, 10.f}, centre, rot);
    addBox({800.f, 400.f, 10.f}, {base, 0.f, -120.f});
    const Vector3 topPoint = centre + rot.rotate({0.f, 0.f, 10.f});
    const auto surfaceZ = [&](float x) { return topPoint.z + std::tan(angle) * (x - topPoint.x); };

    CharacterController ctl;
    ctl.setPosition({base - 100.f, 0.f, surfaceZ(base - 100.f) + 15.f});
    stepFrames(ctl, 60, {0.f, 0.f, 0.f});
    CHECK(ctl.grounded());

    const float speed = 400.f;
    std::vector<float> hspeeds;
    float maxDz = 0.f, prevZ = ctl.position().z;
    float minDz = 1e9f;
    for (int i = 0; i < 60; ++i) {
        const Vector3 before = ctl.position();
        ctl.step(kDt, {speed, 0.f, 0.f}, kGravity);
        const Vector3 after = ctl.position();
        const float dx = after.x - before.x;
        const float dz = after.z - before.z;
        if (i >= 5) {
            hspeeds.push_back(dx / kDt);
            maxDz = std::max(maxDz, dz);
            minDz = std::min(minDz, dz);
        }
        prevZ = after.z;
    }
    float sum = 0.f;
    for (float v : hspeeds) sum += v;
    const float avgSpeed = sum / static_cast<float>(hspeeds.size());
    std::printf("  [cc-ramp] avgHorizontal=%.1f expected=%.1f dz[min=%.2f max=%.2f]\n",
                avgSpeed, speed, minDz, maxDz);
    CHECK(avgSpeed > speed * 0.90f);
    CHECK(avgSpeed < speed * 1.10f);
    // Per-frame rise should be smooth (~tan(35)*dx), not a one-frame snap.
    const float expectedDz = std::tan(angle) * speed * kDt;
    CHECK(maxDz < expectedDz * 1.6f + 0.5f);
    CHECK(minDz > expectedDz * 0.4f - 0.5f);

    // Walk back down the same ramp: horizontal speed and smooth descent must hold too.
    float downSum = 0.f;
    float downMaxUp = -1e9f;
    float downMinDz = 1e9f;
    int downN = 0;
    for (int i = 0; i < 45; ++i) {
        const Vector3 before = ctl.position();
        ctl.step(kDt, {-speed, 0.f, 0.f}, kGravity);
        const Vector3 after = ctl.position();
        const float dx = after.x - before.x;
        const float dz = after.z - before.z;
        if (i >= 5) {
            downSum += -dx / kDt;
            downMaxUp = std::max(downMaxUp, dz);
            downMinDz = std::min(downMinDz, dz);
            ++downN;
        }
    }
    const float downAvg = downSum / downN;
    const float expectedDownDz = -expectedDz;
    std::printf("  [cc-ramp-down] avgHorizontal=%.1f expected=%.1f dz[min=%.2f max=%.2f] grounded=%d\n",
                downAvg, speed, downMinDz, downMaxUp, (int)ctl.grounded());
    CHECK(downAvg > speed * 0.85f);
    CHECK(downAvg < speed * 1.15f);
    CHECK(downMaxUp < 0.5f); // no upward snap while descending
    CHECK(downMinDz > expectedDownDz * 1.6f - 0.5f);
    CHECK(ctl.grounded());
    (void)prevZ;
}

TEST_CASE(character_controller_high_quality_toggle_keeps_ground_motion) {
    const float base = 660000.f;
    addBox({400.f, 400.f, 10.f}, {base, 0.f, -10.f});
    CharacterController c;
    c.setPosition({base, 0.f, 20.f});
    stepFrames(c, 60, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(!c.highQuality());
    c.setHighQuality(true);
    CHECK(c.highQuality());
    stepFrames(c, 5, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    const float startX = c.position().x;
    for (int i = 0; i < 30; ++i) c.step(kDt, {300.f, 0.f, 0.f}, kGravity);
    CHECK(c.position().x - startX > 30.f * 300.f * kDt * 0.85f);
    c.setHighQuality(false);
    CHECK(!c.highQuality());
    stepFrames(c, 5, {0.f, 0.f, 0.f});
    CHECK(c.grounded());

    // The high-quality multi-plane path must also keep slope speed directly when constructed
    // with highQuality enabled.
    const float rampBase = 680000.f;
    const float angle = 35.f * 3.14159265f / 180.f;
    const core::math::Quaternion rot({0.f, 1.f, 0.f}, -angle);
    const Vector3 centre{rampBase, 0.f, 80.f};
    addBox({400.f, 200.f, 10.f}, centre, rot);
    addBox({800.f, 400.f, 10.f}, {rampBase, 0.f, -140.f});
    const Vector3 topPoint = centre + rot.rotate({0.f, 0.f, 10.f});
    const auto surfaceZ = [&](float x) { return topPoint.z + std::tan(angle) * (x - topPoint.x); };
    CharacterControllerOptions hq;
    hq.highQuality = true;
    CharacterController hi(hq);
    CHECK(hi.highQuality());
    hi.setPosition({rampBase - 100.f, 0.f, surfaceZ(rampBase - 100.f) + 15.f});
    stepFrames(hi, 60, {0.f, 0.f, 0.f});
    CHECK(hi.grounded());
    const float hiStartX = hi.position().x;
    for (int i = 0; i < 40; ++i) hi.step(kDt, {300.f, 0.f, 0.f}, kGravity);
    CHECK(hi.position().x - hiStartX > 40.f * 300.f * kDt * 0.85f);
}

TEST_CASE(character_controller_crosses_stair_seams_without_upward_spikes) {
    const float base = 620000.f;
    addBox({300.f, 300.f, 10.f}, {base - 200.f, 0.f, -10.f});
    // Small rise stairs (4 cm rise / 40 cm tread), the shape of prefab seam lips.
    const int steps = 6;
    for (int i = 0; i < steps; ++i) {
        const float top = 4.f * (i + 1);
        addBox({20.f, 150.f, top * 0.5f}, {base + i * 40.f, 0.f, top * 0.5f});
    }
    addBox({200.f, 300.f, 10.f}, {base + steps * 40.f + 160.f, 0.f, 20.f});

    CharacterController ctl;
    ctl.setPosition({base - 40.f, 0.f, 0.f});
    stepFrames(ctl, 30, {0.f, 0.f, 0.f});
    CHECK(ctl.grounded());

    const float speed = 300.f;
    float maxUp = 0.f;
    float lastZ = ctl.position().z;
    float totalX = 0.f;
    int frames = 0;
    for (int i = 0; i < 120; ++i) {
        const Vector3 before = ctl.position();
        ctl.step(kDt, {speed, 0.f, 0.f}, kGravity);
        const Vector3 after = ctl.position();
        const float dz = after.z - before.z;
        if (dz > maxUp) maxUp = dz;
        lastZ = after.z;
        totalX += after.x - before.x;
        ++frames;
        if (after.x > base + steps * 40.f + 10.f) break;
    }
    const float avg = totalX / (frames * kDt);
    std::printf("  [cc-seams] frames=%d avgSpeed=%.1f endZ=%.2f maxUpPerFrame=%.2f\n",
                frames, avg, lastZ, maxUp);
    CHECK(lastZ > 20.f);
    CHECK(avg > speed * 0.85f);
    CHECK(maxUp < 6.f); // no parasitic jump beyond a single 4 cm step + tolerance
}

namespace {
    physics::BodyId meshSlabBox(float x0, float x1, float top, float thickness = 40.f) {
        auto& p = phys();
        const float z0 = top - thickness;
        const float v[8 * 3] = {
            x0, -400.f, z0,   x1, -400.f, z0,   x1, 400.f, z0,   x0, 400.f, z0,
            x0, -400.f, top,  x1, -400.f, top,  x1, 400.f, top,  x0, 400.f, top,
        };
        uint32_t idx[12 * 3] = {
            4,5,6,  4,6,7,   0,2,1,  0,3,2,   0,1,5,  0,5,4,
            3,7,6,  3,6,2,   0,4,7,  0,7,3,   1,2,6,  1,6,5,
        };
        for (size_t t = 0; t < 12; ++t) std::swap(idx[t * 3 + 1], idx[t * 3 + 2]);
        return p.createMeshBody(v, 8, idx, 36, {0.f, 0.f, 0.f}, core::math::Quaternion(),
                                physics::Layer::NonMoving);
    }
}

TEST_CASE(character_controller_mesh_stair_seams_no_large_upward_snap) {
    const float base = 640000.f;
    meshSlabBox(base, base + 400.f, 0.f);
    meshSlabBox(base + 400.f, base + 800.f, 1.53f);
    meshSlabBox(base + 800.f, base + 1200.f, 4.31f);
    addBox({400.f, 400.f, 10.f}, {base + 1400.f, 0.f, 14.31f});

    CharacterController ctl;
    ctl.setPosition({base + 150.f, 0.f, 30.f});
    stepFrames(ctl, 90, {0.f, 0.f, 0.f});
    if (!ctl.grounded()) return;

    const float speed = 300.f;
    float maxUp = 0.f, totalX = 0.f, lastZ = ctl.position().z;
    int frames = 0;
    for (int i = 0; i < 200; ++i) {
        const Vector3 before = ctl.position();
        ctl.step(kDt, {speed, 0.f, 0.f}, kGravity);
        const Vector3 after = ctl.position();
        maxUp = std::max(maxUp, after.z - before.z);
        totalX += after.x - before.x;
        lastZ = after.z;
        ++frames;
        if (after.x > base + 850.f) break;
    }
    const float avg = totalX / (frames * kDt);
    std::printf("  [cc-mesh-seams] frames=%d avgSpeed=%.1f endZ=%.2f maxUp=%.2f lastZ=%.2f\n",
                frames, avg, ctl.position().z, maxUp, lastZ);
    CHECK(ctl.position().x > base + 850.f);
    CHECK(avg > speed * 0.85f);
    CHECK(maxUp < 2.0f);
}

TEST_CASE(character_controller_floor_segment_seams_stay_grounded_and_calm) {
    const float base = 880000.f;
    meshSlabBox(base, base + 400.f, 0.f);
    meshSlabBox(base + 400.f, base + 800.f, 1.0f);
    meshSlabBox(base + 800.f, base + 1200.f, 0.2f);

    CharacterController ctl;
    ctl.setPosition({base + 100.f, 0.f, 30.f});
    stepFrames(ctl, 90, {0.f, 0.f, 0.f});
    CHECK(ctl.grounded());

    const float speed = 300.f;
    float prevZ = ctl.position().z;
    float maxUp = 0.f, maxDown = 0.f;
    int lostFrames = 0;
    for (int i = 0; i < 240; ++i) {
        ctl.step(kDt, {speed, 0.f, 0.f}, kGravity);
        const float z = ctl.position().z;
        maxUp = std::max(maxUp, z - prevZ);
        maxDown = std::min(maxDown, z - prevZ);
        if (!ctl.grounded()) ++lostFrames;
        prevZ = z;
        if (ctl.position().x > base + 1080.f) break;
    }
    std::printf("  [cc-floor-seams] x=%.1f z=%.2f maxUp=%.2f maxDown=%.2f lost=%d\n",
                ctl.position().x - base, ctl.position().z, maxUp, maxDown, lostFrames);
    CHECK(ctl.position().x > base + 1080.f);
    // A short step-down transition may be airborne for a few frames; it must not bounce
    // repeatedly on every seam.
    CHECK(lostFrames <= 4);
    CHECK(maxUp < 1.5f);
    CHECK(maxDown > -1.5f);
    CHECK(near(ctl.position().z, 0.2f + kRestGap, 0.5f));
}

TEST_CASE(character_controller_small_slope_descent_never_moves_camera_up) {
    const float base = 900000.f;
    const float deg = 3.14159265f / 180.f;
    for (float angleDeg : {3.f, 8.f}) {
        const float angle = angleDeg * deg;
        const float bx = base + angleDeg * 10000.f;
        const core::math::Quaternion rot({0.f, 1.f, 0.f}, -angle);
        const Vector3 centre{bx, 0.f, 80.f};
        addBox({400.f, 200.f, 10.f}, centre, rot);
        addBox({800.f, 400.f, 10.f}, {bx, 0.f, -120.f});
        const Vector3 topPoint = centre + rot.rotate({0.f, 0.f, 10.f});
        const auto surfaceZ = [&](float x) {
            return topPoint.z + std::tan(angle) * (x - topPoint.x);
        };

        CharacterController ctl;
        ctl.setPosition({bx + 200.f, 0.f, surfaceZ(bx + 200.f) + 10.f});
        stepFrames(ctl, 60, {0.f, 0.f, 0.f});
        CHECK(ctl.grounded());

        const float speed = 350.f;
        float maxUp = 0.f;
        for (int i = 0; i < 45; ++i) {
            const Vector3 before = ctl.position();
            ctl.step(kDt, {-speed, 0.f, 0.f}, kGravity);
            const Vector3 after = ctl.position();
            maxUp = std::max(maxUp, after.z - before.z);
            CHECK(ctl.grounded());
            CHECK(near(after.z, surfaceZ(after.x), 2.5f));
        }
        std::printf("  [cc-small-slope-down] angle=%.0f maxUp=%.3f\n", angleDeg, maxUp);
        CHECK(maxUp < 0.05f);
    }
}

TEST_CASE(character_controller_descends_standard_stairs_without_air_walk) {
    const float base = 920000.f;
    const float rise = 17.f;
    const float tread = 30.f;
    const int steps = 5;
    const float topZ = rise * steps;
    addBox({400.f, 300.f, 10.f}, {base - 200.f, 0.f, -10.f});
    for (int i = 0; i < steps; ++i) {
        const float top = rise * (i + 1);
        addBox({tread * 0.5f, 150.f, top * 0.5f},
               {base + i * tread, 0.f, top * 0.5f});
    }
    const float landingLeft = base + (steps - 0.5f) * tread;
    addBox({200.f, 300.f, 10.f}, {landingLeft + 200.f, 0.f, topZ - 10.f});

    CharacterController ctl;
    ctl.setPosition({landingLeft + 150.f, 0.f, topZ + 10.f});
    stepFrames(ctl, 60, {0.f, 0.f, 0.f});
    CHECK(ctl.grounded());
    CHECK(near(ctl.position().z, topZ + kRestGap, 0.5f));

    const float speed = 350.f;
    float prevZ = ctl.position().z;
    float maxRise = 0.f;
    int framesWithoutDescent = 0;
    int maxFramesWithoutDescent = 0;
    bool standingWithInvalidBody = false;
    for (int i = 0; i < 120; ++i) {
        ctl.step(kDt, {-speed, 0.f, 0.f}, kGravity);
        const float z = ctl.position().z;
        maxRise = std::max(maxRise, z - prevZ);
        if (ctl.grounded() && ctl.groundBody() == physics::INVALID_BODY)
            standingWithInvalidBody = true;
        if (ctl.position().x < landingLeft - 5.f && z > 5.f) {
            if (z < prevZ - 0.05f) framesWithoutDescent = 0;
            else maxFramesWithoutDescent = std::max(maxFramesWithoutDescent, ++framesWithoutDescent);
        }
        prevZ = z;
        if (ctl.position().x < base - 80.f && ctl.grounded() && z < 2.f) break;
    }
    std::printf("  [cc-stairs-down] maxRise=%.3f maxFramesWithoutDescent=%d\n",
                maxRise, maxFramesWithoutDescent);
    CHECK(ctl.position().x < base + 20.f);
    CHECK(ctl.position().z < 2.f);
    CHECK(maxRise < 0.5f);
    CHECK(!standingWithInvalidBody);
    CHECK(maxFramesWithoutDescent < 12);
}


TEST_CASE(character_controller_flat_floor_seams_do_not_bounce) {
    const float base = 1200000.f;
    meshSlabBox(base, base + 240.f, 0.f);
    meshSlabBox(base + 240.f, base + 480.f, 0.f);
    meshSlabBox(base + 480.f, base + 720.f, 0.f);
    meshSlabBox(base + 720.f, base + 960.f, 0.f);

    for (bool highQuality : {false, true}) {
        CharacterControllerOptions options;
        options.highQuality = highQuality;
        CharacterController ctl(options);
        ctl.setPosition({base + 40.f, 0.f, 30.f});
        stepFrames(ctl, 90, {0.f, 0.f, 0.f});
        CHECK(ctl.grounded());

        float prevZ = ctl.position().z;
        float maxUp = 0.f, maxDown = 0.f;
        bool lostGround = false;
        for (int i = 0; i < 160; ++i) {
            ctl.step(kDt, {300.f, 0.f, 0.f}, kGravity);
            const float z = ctl.position().z;
            maxUp = std::max(maxUp, z - prevZ);
            maxDown = std::min(maxDown, z - prevZ);
            if (!ctl.grounded()) lostGround = true;
            prevZ = z;
            if (ctl.position().x > base + 800.f) break;
        }
        std::printf("  [cc-flat-seams] hq=%d maxUp=%.3f maxDown=%.3f z=%.3f\n",
                    (int)highQuality, maxUp, maxDown, ctl.position().z);
        CHECK(ctl.position().x > base + 800.f);
        CHECK(!lostGround);
        CHECK(maxUp < 0.1f);
        CHECK(maxDown > -0.1f);
        CHECK(near(ctl.position().z, kRestGap, 0.25f));
    }
}

TEST_CASE(character_controller_welded_mesh_floor_seam_does_not_bump) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    const float base = 2100000.f;
    // Two coplanar quads whose shared seam uses separate vertex indices (as Diesel/BSP collision
    // sections commonly do). Welding inside createMeshBody must make the seam edge internal.
    const float v[12 * 3] = {
        -240.f, -300.f, 0.f,   0.f, -300.f, 0.f,   0.f, 300.f, 0.f,   -240.f, 300.f, 0.f,
            0.f, -300.f, 0.f, 240.f, -300.f, 0.f, 240.f, 300.f, 0.f,       0.f, 300.f, 0.f,
    };
    const uint32_t idx[12] = {
        0, 1, 2,  0, 2, 3,
        4, 5, 6,  4, 6, 7,
    };
    const physics::BodyId body = phys.createMeshBody(v, 8, idx, 12, {base, 0.f, 0.f},
                                                     core::math::Quaternion(),
                                                     physics::Layer::NonMoving);
    CHECK(body != physics::INVALID_BODY);

    CharacterController ctl;
    ctl.setPosition({base - 100.f, 0.f, 30.f});
    stepFrames(ctl, 90, {0.f, 0.f, 0.f});
    CHECK(ctl.grounded());

    float prevZ = ctl.position().z;
    float maxUp = 0.f, maxDown = 0.f;
    bool lostGround = false;
    for (int i = 0; i < 90; ++i) {
        ctl.step(kDt, {300.f, 0.f, 0.f}, kGravity);
        const float z = ctl.position().z;
        maxUp = std::max(maxUp, z - prevZ);
        maxDown = std::min(maxDown, z - prevZ);
        if (!ctl.grounded()) lostGround = true;
        prevZ = z;
        if (ctl.position().x > base + 140.f) break;
    }
    std::printf("  [cc-weld-seam] maxUp=%.3f maxDown=%.3f z=%.3f\n",
                maxUp, maxDown, ctl.position().z);
    CHECK(ctl.position().x > base + 140.f);
    CHECK(!lostGround);
    CHECK(maxUp < 0.1f);
    CHECK(maxDown > -0.1f);
}

TEST_CASE(character_controller_does_not_walk_up_tall_obstacle) {
    const float base = 1300000.f;
    addBox({400.f, 300.f, 10.f}, {base, 0.f, -10.f});
    // 40 cm tall prop (safe/box): the capsule geometry must block it, not step over it.
    addBox({50.f, 100.f, 20.f}, {base + 150.f, 0.f, 20.f});

    CharacterController ctl;
    ctl.setPosition({base - 40.f, 0.f, 10.f});
    stepFrames(ctl, 60, {0.f, 0.f, 0.f});
    CHECK(ctl.grounded());

    float maxZ = 0.f;
    for (int i = 0; i < 160; ++i) {
        ctl.step(kDt, {300.f, 0.f, 0.f}, kGravity);
        maxZ = std::max(maxZ, ctl.position().z);
    }
    CHECK(ctl.position().x < base + 90.f);
    CHECK(maxZ < 5.f);
    CHECK(ctl.grounded());
}


TEST_CASE(character_controller_high_quality_climbs_18cm_stairs_without_stalling) {
    const float base = 1900000.f;
    addBox({400.f, 300.f, 10.f}, {base - 200.f, 0.f, -10.f});
    const float rise = 18.f, tread = 30.f;
    const int steps = 5;
    for (int i = 0; i < steps; ++i) {
        const float top = rise * (i + 1);
        addBox({tread * 0.5f, 150.f, top * 0.5f},
               {base + i * tread, 0.f, top * 0.5f});
    }
    addBox({200.f, 300.f, 10.f}, {base + steps * tread + 150.f, 0.f, rise * steps - 10.f});

    CharacterControllerOptions o;
    o.highQuality = true;
    CharacterController c(o);
    c.setPosition({base - 60.f, 0.f, 0.f});
    stepFrames(c, 30, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    bool stalled = false;
    for (int i = 0; i < 120; ++i) {
        const Vector3 before = c.position();
        c.step(kDt, {350.f, 0.f, 0.f}, kGravity);
        if (c.position().x - before.x < 0.01f) stalled = true;
        if (c.position().x > base + steps * tread + 20.f) break;
    }
    std::printf("  [cc-hq-stairs] x=%.1f z=%.2f\n",
                c.position().x - base, c.position().z);
    CHECK(!stalled);
    CHECK(c.position().x > base + steps * tread + 20.f);
    CHECK(c.position().z > rise * steps - 2.f);
}

TEST_CASE(character_controller_effective_floor_threshold_uses_max_cos) {
    const float deg = 3.14159265f / 180.f;
    const auto settle60Ramp = [&](float base, float maxFloorDeg, float maxHardDeg) {
        addBox({150.f, 200.f, 10.f}, {base, 0.f, 60.f},
               core::math::Quaternion({0.f, 1.f, 0.f}, 60.f * deg));
        addBox({600.f, 400.f, 10.f}, {base, 0.f, -80.f});
        CharacterControllerOptions o;
        o.maxFloorAngleDegrees = maxFloorDeg;
        o.maxHardFloorAngleDegrees = maxHardDeg;
        CharacterController c(o);
        c.setPosition({base, 0.f, 120.f});
        stepFrames(c, 180, {0.f, 0.f, 0.f});
        return c;
    };

    // 60-degree ramp (normal.z = 0.5). Effective cosine is max(cos(floor), cos(hard)).
    // floor 70 / hard 80 -> effective 70 -> walkable.
    {
        CharacterController c = settle60Ramp(2500000.f, 70.f, 80.f);
        CHECK(c.grounded());
        CHECK(c.position().z > 30.f);
        CHECK(std::fabs(c.groundNormal().z - 0.5f) < 0.08f);
    }
    // floor 80 / hard 70 -> effective 70 -> walkable as well.
    {
        CharacterController c = settle60Ramp(2520000.f, 80.f, 70.f);
        CHECK(c.grounded());
        CHECK(c.position().z > 30.f);
        CHECK(std::fabs(c.groundNormal().z - 0.5f) < 0.08f);
    }
    // floor 70 / hard 45 -> effective 45 -> 60-degree ramp rejected.
    {
        CharacterController c = settle60Ramp(2540000.f, 70.f, 45.f);
        CHECK(c.position().z < 0.f);
    }
    // floor 45 / hard 70 -> effective 45 -> rejected.
    {
        CharacterController c = settle60Ramp(2560000.f, 45.f, 70.f);
        CHECK(c.position().z < 0.f);
    }
}

TEST_CASE(character_controller_uphill_cost_accumulator_is_observe_only) {
    const float base = 2400000.f;
    const float deg = 3.14159265f / 180.f;
    addBox({500.f, 400.f, 10.f}, {base, 0.f, -10.f});
    addBox({20.f, 150.f, 100.f}, {base + 220.f, 0.f, 100.f}); // vertical wall ahead

    CharacterControllerOptions hq;
    hq.highQuality = true;
    CharacterController c;
    c.setPosition({base, 0.f, 20.f});
    stepFrames(c, 60, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.accumulatedUphillCost() < 1e-4f); // flat walkable stays at zero

    const float wallStart = c.position().x;
    for (int i = 0; i < 90; ++i) c.step(kDt, {300.f, 0.f, 0.f}, kGravity);
    const float peakCost = c.accumulatedUphillCost();
    std::printf("  [cc-uphill-wall] peak=%.4f x=%.1f\n", peakCost, c.position().x - base);
    CHECK(peakCost > 0.2f); // sustained steep wall contact grows the accumulator
    CHECK(peakCost <= 1.0001f);
    CHECK(c.grounded());
    CHECK(c.position().x > wallStart);
    CHECK(c.position().x < base + 175.f); // still blocked by the wall

    // High accumulated cost must not gate walkability or horizontal travel.
    // Low quality also decays only on the cadence vertical frames (4 hits in 20 frames).
    const float backedX = c.position().x;
    for (int i = 0; i < 20; ++i) {
        c.step(kDt, {-300.f, 0.f, 0.f}, kGravity);
        CHECK(c.grounded());
    }
    CHECK(backedX - c.position().x > 20.f * 300.f * kDt * 0.85f);
    const float decayedCost = c.accumulatedUphillCost();
    std::printf("  [cc-uphill-decay] afterBack=%.4f\n", decayedCost);
    CHECK(near(peakCost - decayedCost, 4.f * kDt, 1e-3f));

    // Standing on walkable floor decays back to zero (one sweep per 5 frames at low quality).
    stepFrames(c, 360, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.accumulatedUphillCost() < 1e-4f);

    // A walkable ramp never raises the accumulator while traversed.
    const float rampBase = 2420000.f;
    const float angle = 35.f * deg;
    const core::math::Quaternion rot({0.f, 1.f, 0.f}, -angle);
    const Vector3 centre{rampBase, 0.f, 80.f};
    addBox({400.f, 200.f, 10.f}, centre, rot);
    addBox({800.f, 400.f, 10.f}, {rampBase, 0.f, -120.f});
    const Vector3 topPoint = centre + rot.rotate({0.f, 0.f, 10.f});
    const auto surfaceZ = [&](float x) { return topPoint.z + std::tan(angle) * (x - topPoint.x); };
    CharacterController rampCtl(hq);
    rampCtl.setPosition({rampBase - 100.f, 0.f, surfaceZ(rampBase - 100.f) + 15.f});
    stepFrames(rampCtl, 60, {0.f, 0.f, 0.f});
    CHECK(rampCtl.grounded());
    for (int i = 0; i < 60; ++i) rampCtl.step(kDt, {350.f, 0.f, 0.f}, kGravity);
    CHECK(rampCtl.accumulatedUphillCost() < 1e-4f);

    // Steep contact without a same-frame walkable sweep grows past 1; the next walkable
    // contact snaps it back to at most 1 and decay then brings it to zero.
    const float snapBase = 2440000.f;
    addBox({400.f, 300.f, 10.f}, {snapBase, 0.f, -610.f}); // floor top at -600
    addBox({20.f, 150.f, 380.f}, {snapBase + 120.f, 0.f, -250.f}); // wall spans z -630..130
    CharacterController air(hq);
    air.setPosition({snapBase, 0.f, 80.f});
    for (int i = 0; i < 50; ++i) air.step(kDt, {300.f, 0.f, 0.f}, kGravity);
    const float airCost = air.accumulatedUphillCost();
    std::printf("  [cc-uphill-air] cost=%.4f z=%.1f\n", airCost, air.position().z);
    CHECK(airCost > 1.2f);
    bool landedSnapOk = true;
    for (int i = 0; i < 160 && !air.grounded(); ++i) air.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    CHECK(air.grounded());
    if (air.accumulatedUphillCost() > 1.0001f) landedSnapOk = false;
    CHECK(landedSnapOk);
    stepFrames(air, 120, {0.f, 0.f, 0.f});
    CHECK(air.accumulatedUphillCost() < 1e-4f);
}

TEST_CASE(character_controller_low_quality_vertical_skip_cadence) {
    const float base = 2580000.f;
    const physics::BodyId floor = addBox({500.f, 400.f, 10.f}, {base, 0.f, -10.f});

    // Low quality: standing with gravity/downward desired velocity keeps support stable.
    CharacterController low;
    low.setPosition({base, 0.f, 30.f});
    stepFrames(low, 60, {0.f, 0.f, 0.f});
    CHECK(low.grounded());
    CHECK(low.groundBody() == floor);
    const Vector3 stableNormal = low.groundNormal();
    const float restZ = low.position().z;
    int lostGround = 0;
    int bodyChanged = 0;
    for (int i = 0; i < 20; ++i) {
        low.step(kDt, {0.f, 0.f, -50.f}, kGravity);
        if (!low.grounded()) ++lostGround;
        if (low.groundBody() != floor) ++bodyChanged;
        CHECK(low.position().z > restZ - 0.5f && low.position().z < restZ + 0.5f);
    }
    CHECK(lostGround == 0);
    CHECK(bodyChanged == 0);
    CHECK(low.groundNormal().z > 0.99f);
    CHECK(near(low.groundNormal().dot(stableNormal), 1.f, 1e-3f));

    // Horizontal advance still works while vertical solves are cadence-skipped.
    const float startX = low.position().x;
    int lowLostGround = 0;
    for (int i = 0; i < 60; ++i) {
        low.step(kDt, {300.f, 0.f, -50.f}, kGravity);
        if (!low.grounded()) ++lowLostGround;
    }
    std::printf("  [cc-vskip] advance=%.1f lost=%d z=%.2f\n",
                low.position().x - startX, lowLostGround, low.position().z);
    CHECK(low.position().x - startX > 60.f * 300.f * kDt * 0.85f);
    CHECK(lowLostGround == 0);
    CHECK(near(low.position().z, restZ, 0.5f));
    CHECK(low.groundBody() == floor);

    // Seed uphill telemetry with steep wall contact, then observe the vertical cadence while
    // standing on the flat walkable floor: the accumulator decays only on vertical-solve frames.
    const float seedBase = 2600000.f;
    addBox({500.f, 400.f, 10.f}, {seedBase, 0.f, -10.f});
    addBox({20.f, 150.f, 100.f}, {seedBase + 220.f, 0.f, 100.f});
    CharacterController cadence;
    cadence.setPosition({seedBase, 0.f, 20.f});
    stepFrames(cadence, 60, {0.f, 0.f, 0.f});
    CHECK(cadence.grounded());
    for (int i = 0; i < 90; ++i) cadence.step(kDt, {300.f, 0.f, 0.f}, kGravity);
    for (int i = 0; i < 20; ++i) cadence.step(kDt, {-300.f, 0.f, 0.f}, kGravity);
    const float seededCost = cadence.accumulatedUphillCost();
    CHECK(seededCost > 4.f * kDt);
    int decayFrames = 0;
    float previousCost = seededCost;
    for (int i = 0; i < 20; ++i) {
        cadence.step(kDt, {0.f, 0.f, -50.f}, kGravity);
        const float cost = cadence.accumulatedUphillCost();
        CHECK(cadence.grounded());
        if (cost < previousCost - 1e-6f) {
            ++decayFrames;
            CHECK(near(previousCost - cost, kDt, 1e-4f));
        } else {
            CHECK(near(cost, previousCost, 1e-6f));
        }
        previousCost = cost;
    }
    std::printf("  [cc-vskip] lowDecayFrames=%d/20\n", decayFrames);
    CHECK(decayFrames == 4);

    // High quality divisor is 1: every standing frame decays (dual vertical cast = two sweeps).
    const float airBase = 2620000.f;
    addBox({400.f, 300.f, 10.f}, {airBase, 0.f, -610.f});
    addBox({20.f, 150.f, 380.f}, {airBase + 120.f, 0.f, -250.f});
    CharacterControllerOptions hq;
    hq.highQuality = true;
    CharacterController high(hq);
    high.setPosition({airBase, 0.f, 80.f});
    for (int i = 0; i < 50; ++i) high.step(kDt, {300.f, 0.f, 0.f}, kGravity);
    CHECK(high.accumulatedUphillCost() > 1.2f);
    for (int i = 0; i < 160 && !high.grounded(); ++i)
        high.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    CHECK(high.grounded());
    const float highStartCost = high.accumulatedUphillCost();
    CHECK(highStartCost > 10.f * 2.f * kDt);
    int highDecayFrames = 0;
    previousCost = highStartCost;
    for (int i = 0; i < 10; ++i) {
        high.step(kDt, {0.f, 0.f, -50.f}, kGravity);
        const float cost = high.accumulatedUphillCost();
        CHECK(high.grounded());
        if (cost < previousCost - 1e-6f) {
            ++highDecayFrames;
            CHECK(near(previousCost - cost, 2.f * kDt, 1e-4f));
        }
        previousCost = cost;
    }
    std::printf("  [cc-vskip] highDecayFrames=%d/10\n", highDecayFrames);
    CHECK(highDecayFrames == 10);
}

TEST_CASE(character_controller_horizontal_platform_carry_and_surface_velocity) {
    const float base = 2700000.f;
    const physics::BodyId platform =
        addBox({300.f, 300.f, 10.f}, {base, 0.f, -10.f},
               core::math::Quaternion(), physics::MotionType::Kinematic,
               physics::Layer::NonMoving);
    CHECK(platform != physics::INVALID_BODY);
    phys().setBodyGivesStandingVelocity(platform, true);

    CharacterController c;
    c.setPosition({base, 0.f, 30.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.groundBody() == platform);

    const float startX = c.position().x;
    for (int i = 1; i <= 20; ++i) {
        phys().setBodyTransform(platform, {base + i * 5.f, 0.f, -10.f},
                                core::math::Quaternion());
        c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
        CHECK(c.grounded());
        CHECK(near(c.surfaceVelocity().x, 5.f / kDt, 20.f));
    }
    CHECK(c.position().x - startX > 95.f);
    CHECK(c.surfaceVelocity().x > 250.f);
}

TEST_CASE(character_controller_upward_platform_carry_lifts_character) {
    const float base = 2800000.f;
    const physics::BodyId platform =
        addBox({300.f, 300.f, 10.f}, {base, 0.f, -10.f},
               core::math::Quaternion(), physics::MotionType::Kinematic,
               physics::Layer::NonMoving);
    CHECK(platform != physics::INVALID_BODY);
    phys().setBodyGivesStandingVelocity(platform, true);

    CharacterController c;
    c.setPosition({base, 0.f, 30.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.groundBody() == platform);

    const float startZ = c.position().z;
    for (int i = 1; i <= 15; ++i) {
        phys().setBodyTransform(platform, {base, 0.f, -10.f + i * 2.f},
                                core::math::Quaternion());
        c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
        CHECK(c.grounded());
    }
    CHECK(c.position().z - startZ > 24.f);
    CHECK(c.surfaceVelocity().z > 100.f);
}

TEST_CASE(character_controller_downward_platform_motion_does_not_pull_down) {
    const float base = 2820000.f;
    const physics::BodyId platform =
        addBox({300.f, 300.f, 10.f}, {base, 0.f, -10.f},
               core::math::Quaternion(), physics::MotionType::Kinematic,
               physics::Layer::NonMoving);
    CHECK(platform != physics::INVALID_BODY);
    phys().setBodyGivesStandingVelocity(platform, true);

    CharacterController c;
    c.setPosition({base, 0.f, 30.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.groundBody() == platform);

    const float startZ = c.position().z;
    phys().setBodyTransform(platform, {base, 0.f, -15.f}, core::math::Quaternion());
    c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    // Gravity integration may lower the feet by a fraction of a centimetre, but the 5 cm
    // downward platform move must not be carried into the character.
    CHECK(c.position().z > startZ - 1.f);
}

TEST_CASE(character_controller_rotating_platform_does_not_push_character_down) {
    const float base = 2900000.f;
    const physics::BodyId platform =
        addBox({300.f, 300.f, 10.f}, {base, 0.f, -10.f},
               core::math::Quaternion(), physics::MotionType::Kinematic,
               physics::Layer::NonMoving);
    CHECK(platform != physics::INVALID_BODY);
    phys().setBodyGivesStandingVelocity(platform, true);

    CharacterController c;
    c.setPosition({base + 100.f, 0.f, 30.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.groundBody() == platform);

    const Vector3 start = c.position();
    const float angle = 5.f * 3.14159265f / 180.f;
    const core::math::Quaternion rot({0.f, 1.f, 0.f}, angle);
    phys().setBodyTransform(platform, {base, 0.f, -10.f}, rot);
    c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    // Horizontal swing from the rotation is carried, while the downward component of the
    // rotating offset is removed (only gravity integration may lower the feet).
    CHECK(std::fabs(c.position().x - start.x) > 0.1f);
    CHECK(c.position().z > start.z - 1.f);
}

TEST_CASE(character_controller_samples_support_surface_angular_velocity) {
    const float base = 3000000.f;
    const physics::BodyId platform =
        addBox({300.f, 300.f, 10.f}, {base, 0.f, -10.f},
               core::math::Quaternion(), physics::MotionType::Kinematic,
               physics::Layer::NonMoving);
    CHECK(platform != physics::INVALID_BODY);
    phys().setBodyGivesStandingVelocity(platform, true);

    CharacterController c;
    c.setPosition({base, 0.f, 30.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.groundBody() == platform);
    CHECK(c.surfaceAngularVelocity().length() < 1e-5f);

    phys().setBodyAngularVelocity(platform, {0.f, 0.f, 1.5f});
    c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    CHECK(c.grounded());
    CHECK(near(c.surfaceAngularVelocity().z, 1.5f, 0.05f));
    CHECK(c.surfaceAngularVelocity().length() > 1.f);

    CharacterController copy(c);
    CHECK(near(copy.surfaceAngularVelocity().z, 1.5f, 0.05f));
    CharacterController assigned;
    assigned = c;
    CHECK(near(assigned.surfaceAngularVelocity().z, 1.5f, 0.05f));
}


TEST_CASE(analytic_overlap_reports_sphere_capsule_and_box_contacts) {
    const float radius = 10.f;
    const float halfHeight = 30.f; // cylHalf = 20, spine is 40 long

    const float sphereBase = 3300000.f;
    const physics::BodyId sphere =
        phys().createSphere(10.f, {sphereBase, 0.f, 0.f}, core::math::Quaternion(),
                            physics::MotionType::Static, physics::Layer::NonMoving);
    CHECK(sphere != physics::INVALID_BODY);
    auto sphereContacts = phys().overlapCapsuleAnalytic(
        {sphereBase + 15.f, 0.f, 0.f}, radius, halfHeight);
    bool foundSphere = false;
    for (const auto& c : sphereContacts) {
        if (c.body != sphere) continue;
        foundSphere = true;
        CHECK(near(c.normal.x, 1.f, 0.02f));
        CHECK(near(c.normal.z, 0.f, 0.02f));
        CHECK(near(c.depth, 5.f, 0.1f));
    }
    CHECK(foundSphere);

    const float capsuleBase = 3350000.f;
    const physics::BodyId obstacleCapsule =
        phys().createCapsule(8.f, 20.f, {capsuleBase, 0.f, 0.f}, core::math::Quaternion(),
                             physics::MotionType::Static, physics::Layer::NonMoving);
    CHECK(obstacleCapsule != physics::INVALID_BODY);
    auto capsuleContacts = phys().overlapCapsuleAnalytic(
        {capsuleBase + 15.f, 0.f, 0.f}, radius, halfHeight);
    bool foundCapsule = false;
    for (const auto& c : capsuleContacts) {
        if (c.body != obstacleCapsule) continue;
        foundCapsule = true;
        CHECK(near(c.normal.x, 1.f, 0.02f));
        CHECK(near(c.depth, 3.f, 0.1f));
    }
    CHECK(foundCapsule);

    const float boxBase = 3400000.f;
    const physics::BodyId box =
        addBox({20.f, 20.f, 10.f}, {boxBase, 0.f, 0.f});
    CHECK(box != physics::INVALID_BODY);
    auto boxContacts = phys().overlapCapsuleAnalytic(
        {boxBase, 0.f, 25.f}, radius, halfHeight);
    bool foundBox = false;
    for (const auto& c : boxContacts) {
        if (c.body != box) continue;
        foundBox = true;
        CHECK(near(c.normal.z, 1.f, 0.02f));
        CHECK(near(c.depth, 15.f, 0.1f));
    }
    CHECK(foundBox);
}

TEST_CASE(analytic_overlap_handles_rotated_box_convex_and_mesh_both_windings) {
    const float radius = 10.f;
    const float halfHeight = 30.f;
    const float deg = 3.14159265f / 180.f;

    const float boxBase = 3450000.f;
    const core::math::Quaternion rot({0.f, 0.f, 1.f}, 45.f * deg);
    const Vector3 localY = rot.rotate({0.f, 1.f, 0.f});
    const Vector3 boxCentre{boxBase, 0.f, 0.f};
    const physics::BodyId box =
        addBox({20.f, 10.f, 10.f}, boxCentre, rot);
    CHECK(box != physics::INVALID_BODY);
    const Vector3 queryCentre = boxCentre + localY * 13.f;
    auto boxContacts = phys().overlapCapsuleAnalytic(queryCentre, radius, halfHeight);
    bool foundBox = false;
    for (const auto& c : boxContacts) {
        if (c.body != box) continue;
        foundBox = true;
        CHECK(near(c.normal.dot(localY), 1.f, 0.02f));
        CHECK(near(c.normal.z, 0.f, 0.02f));
        CHECK(near(c.depth, 7.f, 0.1f));
    }
    CHECK(foundBox);

    const float convexBase = 3500000.f;
    const float hv = 15.f;
    const float verts[8 * 3] = {
        -hv, -hv, -hv,  hv, -hv, -hv,
        -hv,  hv, -hv,  hv,  hv, -hv,
        -hv, -hv,  hv,  hv, -hv,  hv,
        -hv,  hv,  hv,  hv,  hv,  hv,
    };
    const physics::BodyId convex = phys().createConvexHullBody(
        verts, 8, {convexBase, 0.f, 0.f}, core::math::Quaternion(),
        physics::MotionType::Static, physics::Layer::NonMoving);
    CHECK(convex != physics::INVALID_BODY);
    auto convexContacts = phys().overlapCapsuleAnalytic(
        {convexBase + 20.f, 0.f, 0.f}, radius, halfHeight);
    bool foundConvex = false;
    for (const auto& c : convexContacts) {
        if (c.body != convex) continue;
        foundConvex = true;
        CHECK(near(c.normal.x, 1.f, 0.02f));
        CHECK(near(c.depth, 5.f, 0.1f));
    }
    CHECK(foundConvex);

    const float meshBase = 3550000.f;
    const physics::BodyId ccw =
        meshQuad({meshBase - 400.f, -400.f, 0.f}, {meshBase + 400.f, 400.f, 0.f}, false);
    const physics::BodyId cw =
        meshQuad({meshBase + 1000.f - 400.f, -400.f, 0.f},
                 {meshBase + 1000.f + 400.f, 400.f, 0.f}, true);
    CHECK(ccw != physics::INVALID_BODY);
    CHECK(cw != physics::INVALID_BODY);

    auto checkMesh = [&](physics::BodyId id, float baseX) {
        auto contacts = phys().overlapCapsuleAnalytic({baseX, 0.f, 10.f}, radius, halfHeight);
        bool found = false;
        for (const auto& c : contacts) {
            if (c.body != id) continue;
            found = true;
            CHECK(near(c.normal.z, 1.f, 0.02f));
            CHECK(near(c.depth, 20.f, 0.2f));
        }
        CHECK(found);
    };
    checkMesh(ccw, meshBase - 150.f);
    checkMesh(cw, meshBase + 1000.f - 150.f);
}

TEST_CASE(controller_honors_per_body_slope_override_and_depenetration_skip) {
    const float deg = 3.14159265f / 180.f;
    const float rampBase = 3600000.f;
    // 30-degree ramp: top normal z = cos(30) ~= 0.866, walkable by the default 70-degree limit.
    const core::math::Quaternion rampRot({0.f, 1.f, 0.f}, 30.f * deg);
    const physics::BodyId ramp = addBox({300.f, 300.f, 10.f}, {rampBase, 0.f, 0.f}, rampRot);
    CHECK(ramp != physics::INVALID_BODY);
    const Vector3 rampNormal = rampRot.rotate({0.f, 0.f, 1.f});
    // Place the controller so its capsule penetrates the ramp top by a small amount.
    const Vector3 startPos{rampBase, 0.f, 5.f};
    const Vector3 noGravity{0.f, 0.f, 0.f};

    CharacterController normal;
    normal.setPosition(startPos);
    normal.setDepenetrationEnabled(true);
    normal.step(kDt, {0.f, 0.f, 0.f}, noGravity);
    normal.step(kDt, {0.f, 0.f, 0.f}, noGravity);
    CHECK(normal.grounded());

    // With an override requiring a nearly flat surface, the same ramp is no longer standing.
    phys().setBodySlopeCosOverride(ramp, true, 0.99f);
    CharacterController strict;
    strict.setPosition(startPos);
    strict.setDepenetrationEnabled(true);
    strict.step(kDt, {0.f, 0.f, 0.f}, noGravity);
    strict.step(kDt, {0.f, 0.f, 0.f}, noGravity);
    CHECK(!strict.grounded());
    float outCos = 0.f;
    CHECK(phys().getBodySlopeCosOverride(ramp, outCos));
    CHECK(near(outCos, 0.99f, 1e-4f));
    phys().setBodySlopeCosOverride(ramp, false, 0.f);
    CHECK(!phys().getBodySlopeCosOverride(ramp, outCos));

    const float floorBase = 3650000.f;
    const physics::BodyId floor = addBox({300.f, 300.f, 10.f}, {floorBase, 0.f, -10.f});
    CHECK(floor != physics::INVALID_BODY);
    const Vector3 overlapPos{floorBase, 0.f, -5.f};

    CharacterController pushed;
    pushed.setPosition(overlapPos);
    pushed.setDepenetrationEnabled(true);
    pushed.step(kDt, {0.f, 0.f, 0.f}, noGravity);
    pushed.step(kDt, {0.f, 0.f, 0.f}, noGravity);

    phys().setBodyMoverDepenetrationEnabled(floor, false);
    CHECK(!phys().bodyMoverDepenetrationEnabled(floor));
    CharacterController skipped;
    skipped.setPosition(overlapPos);
    skipped.setDepenetrationEnabled(true);
    skipped.step(kDt, {0.f, 0.f, 0.f}, noGravity);
    skipped.step(kDt, {0.f, 0.f, 0.f}, noGravity);
    CHECK(near(skipped.position().z, overlapPos.z, 0.01f));
    CHECK(skipped.position().z < pushed.position().z - 1.f);
    CHECK(!skipped.grounded());
    phys().setBodyMoverDepenetrationEnabled(floor, true);
}

TEST_CASE(character_controller_carries_yaw_on_rotating_support) {
    const float base = 3700000.f;
    const physics::BodyId platform =
        addBox({300.f, 300.f, 10.f}, {base, 0.f, -10.f},
               core::math::Quaternion(), physics::MotionType::Kinematic,
               physics::Layer::NonMoving);
    CHECK(platform != physics::INVALID_BODY);
    phys().setBodyGivesStandingVelocity(platform, true);

    CharacterController c;
    c.setPosition({base, 0.f, 30.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.groundBody() == platform);
    CHECK(near(c.orientation().yaw(), 0.f, 1e-3f));

    phys().setBodyAngularVelocity(platform, {0.f, 0.f, 1.5f});
    const float expectedDeg = 1.5f * kDt * 180.f / 3.14159265f;
    c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    CHECK(c.grounded());
    CHECK(near(c.orientation().yaw(), expectedDeg, 0.1f));
    CHECK(near(c.orientation().x, 0.f, 1e-4f));
    CHECK(near(c.orientation().y, 0.f, 1e-4f));
    CHECK(near(c.orientation().length(), 1.f, 1e-3f));

    c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    CHECK(near(c.orientation().yaw(), 2.f * expectedDeg, 0.15f));

    CharacterController copy(c);
    CHECK(near(copy.orientation().yaw(), c.orientation().yaw(), 1e-3f));
    CharacterController assigned;
    assigned = c;
    CHECK(near(assigned.orientation().yaw(), c.orientation().yaw(), 1e-3f));
}

TEST_CASE(character_controller_yaw_carry_requires_grounded_downward_motion) {
    const float base = 3720000.f;
    const physics::BodyId platform =
        addBox({300.f, 300.f, 10.f}, {base, 0.f, -10.f},
               core::math::Quaternion(), physics::MotionType::Kinematic,
               physics::Layer::NonMoving);
    CHECK(platform != physics::INVALID_BODY);
    phys().setBodyGivesStandingVelocity(platform, true);

    CharacterController c;
    c.setPosition({base, 0.f, 30.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());
    CHECK(c.groundBody() == platform);

    phys().setBodyAngularVelocity(platform, {0.f, 0.f, 1.5f});
    const float startYaw = c.orientation().yaw();
    // Rising off the support: grounded but velocity along up is positive, so no carry.
    c.step(kDt, {0.f, 0.f, 470.f}, kGravity);
    CHECK(!c.grounded());
    CHECK(near(c.orientation().yaw(), startYaw, 1e-3f));

    // Airborne steps also do not carry yaw.
    c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    CHECK(!c.grounded());
    CHECK(near(c.orientation().yaw(), startYaw, 1e-3f));
}

TEST_CASE(character_controller_clamps_orientation_to_pure_yaw) {
    const float base = 3740000.f;
    addBox({500.f, 500.f, 10.f}, {base, 0.f, -10.f});
    CharacterController c;
    c.setPosition({base, 0.f, 30.f});
    stepFrames(c, 90, {0.f, 0.f, 0.f});
    CHECK(c.grounded());

    c.setOrientation(core::math::Quaternion::fromEuler(30.f, 20.f, 10.f));
    c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    const core::math::Quaternion q = c.orientation();
    CHECK(near(q.yaw(), 30.f, 0.1f));
    CHECK(near(q.pitch(), 0.f, 0.05f));
    CHECK(near(q.roll(), 0.f, 0.05f));
    CHECK(near(q.x, 0.f, 1e-5f));
    CHECK(near(q.y, 0.f, 1e-5f));
    CHECK(near(q.length(), 1.f, 1e-3f));

    // Zero/degenerate orientation falls back to identity.
    c.setOrientation(core::math::Quaternion(0.f, 0.f, 0.f, 0.f));
    c.step(kDt, {0.f, 0.f, 0.f}, kGravity);
    CHECK(near(c.orientation().x, 0.f, 1e-5f));
    CHECK(near(c.orientation().y, 0.f, 1e-5f));
    CHECK(near(c.orientation().z, 0.f, 1e-5f));
    CHECK(near(c.orientation().w, 1.f, 1e-5f));
}

TEST_CASE(character_controller_stiff_state_and_solver_selection) {
    CharacterControllerOptions defaults;
    CHECK(!defaults.stiff);
    CharacterController c(defaults);
    CHECK(!c.stiff());
    CHECK(!c.options().stiff);
    c.setStiff(true);
    CHECK(c.stiff());
    CHECK(c.options().stiff);
    CharacterController copy(c);
    CHECK(copy.stiff());
    copy.setStiff(false);
    CHECK(!copy.stiff());
    CHECK(c.stiff());

    const float base = 3760000.f;
    addBox({500.f, 300.f, 10.f}, {base, 0.f, -10.f});
    addBox({20.f, 200.f, 100.f}, {base + 250.f, 0.f, 100.f});
    CharacterControllerOptions opts;
    opts.stiff = true;
    CharacterController stiff(opts);
    CHECK(stiff.stiff());
    stiff.setPosition({base, 0.f, 20.f});
    stepFrames(stiff, 90, {0.f, 0.f, 0.f});
    CHECK(stiff.grounded());

    const float startX = stiff.position().x;
    for (int i = 0; i < 60; ++i) stiff.step(kDt, {300.f, 0.f, 0.f}, kGravity);
    CHECK(stiff.grounded());
    CHECK(stiff.position().x > startX + 20.f);
    CHECK(stiff.position().x < base + 210.f);
}
