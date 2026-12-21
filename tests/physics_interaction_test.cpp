// Neutral physics queries and trigger transitions: overlapBox, raycast, MoveKinematic and
// sensor enter/exit cleanup. All geometry lives far from the fixtures of other physics cases.
#include "test_main.hpp"
#include "physics/PhysicsWorld.hpp"
#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

using core::math::Quaternion;
using core::math::Vector3;

namespace {
    bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }

    struct BodyGuard {
        std::vector<physics::BodyId> ids;
        ~BodyGuard() {
            auto& phys = physics::PhysicsWorld::instance();
            for (auto id : ids) phys.removeBody(id);
        }
        physics::BodyId add(physics::BodyId id) {
            if (id != physics::INVALID_BODY) ids.push_back(id);
            return id;
        }
    };

    physics::PhysicsWorld& readyWorld() {
        auto& phys = physics::PhysicsWorld::instance();
        if (!phys.ready()) phys.init();
        return phys;
    }

    int countEntered(const std::vector<physics::TriggerEvent>& events,
                     physics::BodyId trigger, physics::BodyId other) {
        int count = 0;
        for (const auto& event : events)
            if (event.triggerBody == trigger && event.otherBody == other && event.entered) ++count;
        return count;
    }

    int countExited(const std::vector<physics::TriggerEvent>& events,
                    physics::BodyId trigger, physics::BodyId other) {
        int count = 0;
        for (const auto& event : events)
            if (event.triggerBody == trigger && event.otherBody == other && !event.entered) ++count;
        return count;
    }

    // Kinematic MoveKinematic derives velocity from target-current over dt. Step once to move
    // there, then stop the body with a zero-delta call and step again so the next collision pass
    // observes the settled pose.
    void moveAndSettle(physics::PhysicsWorld& phys, physics::BodyId id,
                       const Vector3& target, const Quaternion& rot, float dt) {
        phys.moveKinematic(id, target, rot, dt);
        phys.step(dt);
        phys.moveKinematic(id, target, rot, dt);
        phys.step(dt);
    }
}

TEST_CASE(physics_overlap_box_finds_inside_not_outside) {
    auto& phys = readyWorld();
    BodyGuard guard;
    const Quaternion rot;
    const auto inside = guard.add(phys.createBox({50.f, 50.f, 50.f}, {-30000.f, 0.f, 0.f}, rot,
                                                  physics::MotionType::Static,
                                                  physics::Layer::NonMoving));
    const auto outside = guard.add(phys.createBox({50.f, 50.f, 50.f}, {-29200.f, 0.f, 0.f}, rot,
                                                   physics::MotionType::Static,
                                                   physics::Layer::NonMoving));
    CHECK(inside != physics::INVALID_BODY);
    CHECK(outside != physics::INVALID_BODY);

    const auto found = phys.overlapBox({-30000.f, 0.f, 0.f}, {100.f, 100.f, 100.f}, rot);
    CHECK(std::find(found.begin(), found.end(), inside) != found.end());
    CHECK(std::find(found.begin(), found.end(), outside) == found.end());

    const auto empty = phys.overlapBox({-29600.f, 0.f, 0.f}, {10.f, 10.f, 10.f}, rot);
    CHECK(std::find(empty.begin(), empty.end(), inside) == empty.end());
    CHECK(std::find(empty.begin(), empty.end(), outside) == empty.end());
}

TEST_CASE(physics_raycast_hits_static_and_kinematic_bodies) {
    auto& phys = readyWorld();
    BodyGuard guard;
    const Quaternion rot;
    const auto staticBox = guard.add(phys.createBox({25.f, 25.f, 25.f}, {-31000.f, 0.f, 50.f}, rot,
                                                     physics::MotionType::Static,
                                                     physics::Layer::NonMoving));
    const auto kinematic = guard.add(phys.createBox({10.f, 30.f, 50.f}, {-30500.f, 100.f, 50.f}, rot,
                                                     physics::MotionType::Kinematic,
                                                     physics::Layer::Moving));
    CHECK(staticBox != physics::INVALID_BODY);
    CHECK(kinematic != physics::INVALID_BODY);

    const auto hitStatic = phys.raycast({-31000.f, -200.f, 50.f}, {-31000.f, 200.f, 50.f});
    CHECK(hitStatic.hit);
    CHECK_EQ(hitStatic.body, staticBox);
    CHECK(near(hitStatic.point.x, -31000.f));
    CHECK(near(hitStatic.point.y, -25.f));
    CHECK(near(hitStatic.point.z, 50.f));
    CHECK(near(hitStatic.normal.y, -1.f));

    const auto hitKinematic = phys.raycast({-30500.f, 0.f, 50.f}, {-30500.f, 200.f, 50.f});
    CHECK(hitKinematic.hit);
    CHECK_EQ(hitKinematic.body, kinematic);
    CHECK(near(hitKinematic.point.y, 70.f));

    const auto miss = phys.raycast({-35000.f, 500.f, 500.f}, {-35000.f, 500.f, 600.f});
    CHECK(!miss.hit);
}

TEST_CASE(physics_move_kinematic_moves_collider) {
    auto& phys = readyWorld();
    BodyGuard guard;
    const Quaternion rot;
    const auto door = guard.add(phys.createBox({10.f, 30.f, 50.f}, {-31000.f, 100.f, 50.f}, rot,
                                                physics::MotionType::Kinematic,
                                                physics::Layer::NonMoving));
    CHECK(door != physics::INVALID_BODY);

    const auto before = phys.raycast({-31000.f, 0.f, 50.f}, {-31000.f, 200.f, 50.f});
    CHECK(before.hit);
    CHECK_EQ(before.body, door);
    CHECK(near(before.point.y, 70.f));

    phys.moveKinematic(door, {-30750.f, 100.f, 50.f}, rot, 1.f / 60.f);
    phys.step(1.f / 60.f);

    const auto oldRay = phys.raycast({-31000.f, 0.f, 50.f}, {-31000.f, 200.f, 50.f});
    CHECK(!oldRay.hit || oldRay.body != door);
    const auto newRay = phys.raycast({-30750.f, 0.f, 50.f}, {-30750.f, 200.f, 50.f});
    CHECK(newRay.hit);
    CHECK_EQ(newRay.body, door);
    CHECK(near(newRay.point.x, -30750.f));
    CHECK(near(newRay.point.y, 70.f));
}

TEST_CASE(physics_trigger_enter_and_exit_fire_once) {
    auto& phys = readyWorld();
    BodyGuard guard;
    const Quaternion rot;
    const auto trigger = guard.add(phys.createBox({50.f, 50.f, 50.f}, {-30000.f, -200.f, 50.f}, rot,
                                                  physics::MotionType::Static,
                                                  physics::Layer::NonMoving, true));
    const auto kinematic = guard.add(phys.createBox({10.f, 10.f, 10.f}, {-30000.f, -400.f, 50.f}, rot,
                                                     physics::MotionType::Kinematic,
                                                     physics::Layer::Moving));
    CHECK(trigger != physics::INVALID_BODY);
    CHECK(kinematic != physics::INVALID_BODY);
    phys.drainTriggerEvents();

    moveAndSettle(phys, kinematic, {-30000.f, -200.f, 50.f}, rot, 1.f / 60.f);
    auto events = phys.drainTriggerEvents();
    CHECK_EQ(countEntered(events, trigger, kinematic), 1);
    CHECK_EQ(countExited(events, trigger, kinematic), 0);

    // Staying inside must not re-fire the enter event.
    for (int i = 0; i < 4; ++i) {
        phys.step(1.f / 60.f);
        events = phys.drainTriggerEvents();
        CHECK_EQ(countEntered(events, trigger, kinematic), 0);
        CHECK_EQ(countExited(events, trigger, kinematic), 0);
    }

    moveAndSettle(phys, kinematic, {-30000.f, -400.f, 50.f}, rot, 1.f / 60.f);
    events = phys.drainTriggerEvents();
    CHECK_EQ(countEntered(events, trigger, kinematic), 0);
    CHECK_EQ(countExited(events, trigger, kinematic), 1);

    phys.step(1.f / 60.f);
    events = phys.drainTriggerEvents();
    CHECK_EQ(countExited(events, trigger, kinematic), 0);
}

TEST_CASE(physics_trigger_reports_dynamic_body_and_removal_clears_pairs) {
    auto& phys = readyWorld();
    BodyGuard guard;
    const Quaternion rot;
    const auto trigger = guard.add(phys.createBox({60.f, 60.f, 60.f}, {-30000.f, 400.f, 50.f}, rot,
                                                  physics::MotionType::Static,
                                                  physics::Layer::NonMoving, true));
    const auto dynamic = guard.add(phys.createBox({10.f, 10.f, 10.f}, {-30000.f, 400.f, 50.f}, rot,
                                                  physics::MotionType::Dynamic,
                                                  physics::Layer::Moving));
    CHECK(trigger != physics::INVALID_BODY);
    CHECK(dynamic != physics::INVALID_BODY);
    phys.drainTriggerEvents();

    for (int i = 0; i < 4; ++i) phys.step(1.f / 60.f);
    auto events = phys.drainTriggerEvents();
    CHECK_EQ(countEntered(events, trigger, dynamic), 1);

    // Destroying the trigger while the dynamic body is inside clears active pairs and queued
    // events without leaving dangling body ids behind.
    phys.destroyBody(trigger);
    CHECK(phys.drainTriggerEvents().empty());
    phys.step(1.f / 60.f);
    events = phys.drainTriggerEvents();
    for (const auto& event : events) {
        CHECK(event.triggerBody != trigger);
        CHECK(event.otherBody != trigger);
    }
    guard.ids.erase(std::remove(guard.ids.begin(), guard.ids.end(), trigger), guard.ids.end());
}
