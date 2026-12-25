// General PhysicsWorld behaviour kept from the former charactermover_test suite (body promotion,
// impulse scaling, constraints, collision filters) plus neutral CharacterController-adjacent
// checks. Mover contract tests live in the Diesel module test suite.
#include "test_main.hpp"
#include "physics/PhysicsWorld.hpp"
#include "physics/PhysicsOptions.hpp"
#include "core/Math/Quaternion.hpp"

#include <cmath>

using core::math::Vector3;

namespace {
    bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }
    constexpr float kDt = 1.f / 60.f;
}

TEST_CASE(physics_world_options_defaults_are_preserved) {
    physics::PhysicsWorldOptions opts;
    CHECK(near(opts.gravity.x, 0.f));
    CHECK(near(opts.gravity.y, 0.f));
    CHECK(near(opts.gravity.z, -981.f));
    CHECK(near(opts.unitsPerMetre, 100.f));
    CHECK(opts.upAxis == physics::UpAxis::Z);
}

TEST_CASE(physics_mover_transparency_flag) {
    auto& phys = physics::PhysicsWorld::instance();
    const physics::BodyId id = 12345u;
    CHECK(phys.bodyCollidesWithMover(id));
    phys.setBodyMoverCollision(id, false);
    CHECK(!phys.bodyCollidesWithMover(id));
    phys.setBodyMoverCollision(id, true);
    CHECK(phys.bodyCollidesWithMover(id));
    CHECK(phys.bodyCollidesWithMover(physics::INVALID_BODY));
}
TEST_CASE(body_promoted_to_dynamic_falls_and_rests_on_the_floor) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static physics::BodyId promoFloor = physics::INVALID_BODY;
    if (promoFloor == physics::INVALID_BODY)
        promoFloor = phys.createBox({400.f, 400.f, 10.f}, {100000.f, 0.f, -10.f},
                                    core::math::Quaternion(), physics::MotionType::Static,
                                    physics::Layer::NonMoving);

    // Created exactly as the loader creates a `template="static"` body: Static, on NonMoving.
    const physics::BodyId bag =
        phys.createBox({10.f, 10.f, 10.f}, {100000.f, 0.f, 300.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
    if (bag == physics::INVALID_BODY) return;

    core::math::Vector3 p0; core::math::Quaternion r0;
    phys.getBodyTransform(bag, p0, r0);
    CHECK(near(p0.z, 300.f, 0.5f));

    phys.setBodyMotionType(bag, physics::MotionType::Dynamic);   // what body:set_dynamic() does
    CHECK(phys.getBodyMotionType(bag) == physics::MotionType::Dynamic);
    CHECK(phys.getBodyMass(bag) > 1.f);

    for (int i = 0; i < 180; ++i) phys.step(kDt);

    core::math::Vector3 p1; core::math::Quaternion r1;
    phys.getBodyTransform(bag, p1, r1);
    std::printf("  [promote] z %.1f -> %.1f\n", p0.z, p1.z);

    CHECK(p1.z < 200.f);                 // it fell
    CHECK(p1.z > -50.f);                 // and did NOT sink through the floor
}

// Jolt caps a body's speed at MotionProperties::mMaxLinearVelocity, default 500 вЂ” in METRES per
// second. In this centimetre world that silently clamps everything to 5 m/s, which is what made a
// thrown bag "very weak": three different throws all came out at |v| = 500.0 exactly, whatever the
// impulse. The clamp has to be raised with the units.
TEST_CASE(impulse_is_not_clamped_by_a_metre_scale_speed_limit) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    const physics::BodyId b =
        phys.createBox({10.f, 10.f, 10.f}, {120000.f, 0.f, 500.f}, core::math::Quaternion(),
                       physics::MotionType::Dynamic, physics::Layer::Moving);
    if (b == physics::INVALID_BODY) return;

    const float m = phys.getBodyMass(b);
    CHECK(m > 1.f);

    // An impulse worth 1800 cm/s вЂ” the scale of a real bag throw.
    phys.addBodyImpulse(b, {0.f, -1800.f * m, 0.f});
    const core::math::Vector3 v = phys.getBodyLinearVelocity(b);
    const float speed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    std::printf("  [speedcap] mass=%.2f => |v|=%.1f (clamped would be 500)\n", m, speed);

    CHECK(speed > 1000.f);        // not clamped to the metre-scale 500
    CHECK(speed < 2200.f);        // and not inflated either
}

// Removing a disabled body (logical unit deletion may remove authored-disabled/disabled bodies)
// must not call RemoveBody on a body already absent from the broadphase.
TEST_CASE(remove_body_after_disable_is_safe) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    const Vector3 base(46000.f, 40000.f, 5000.f);
    const auto b = phys.createBox({10.f, 10.f, 10.f}, base, core::math::Quaternion(),
                                  physics::MotionType::Dynamic, physics::Layer::Moving);
    CHECK(b != physics::INVALID_BODY);
    phys.setBodyEnabled(b, false);
    CHECK(!phys.isBodyActive(b));
    phys.removeBody(b); // previously crashed in Jolt QuadTree::RemoveBodies
}

// Native body velocity APIs are split: set_velocity writes linear only, set_angular_velocity
// writes angular only; keyframed bodies move through MoveKinematic so Jolt derives velocity.
TEST_CASE(body_velocity_splits_and_kinematic_move_sets_velocity) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    const Vector3 base(45000.f, 40000.f, 5000.f);
    const auto dyn = phys.createBox({10.f, 10.f, 10.f}, base, core::math::Quaternion(),
                                    physics::MotionType::Dynamic, physics::Layer::Moving);
    CHECK(dyn != physics::INVALID_BODY);
    phys.setBodyAngularVelocity(dyn, {0.f, 0.f, 2.5f});
    phys.setBodyLinearVelocity(dyn, {120.f, 0.f, 0.f});
    const Vector3 lin = phys.getBodyLinearVelocity(dyn);
    const Vector3 ang = phys.getBodyAngularVelocity(dyn);
    CHECK(near(lin.x, 120.f, 0.1f));
    CHECK(near(ang.z, 2.5f, 0.01f)); // linear setter leaves angular untouched

    const auto kin = phys.createBox({10.f, 10.f, 10.f}, base + Vector3(0.f, 200.f, 0.f),
                                    core::math::Quaternion(),
                                    physics::MotionType::Kinematic, physics::Layer::NonMoving);
    CHECK(kin != physics::INVALID_BODY);
    phys.moveBodyKinematic(kin, base + Vector3(0.f, 200.f, 0.f) + Vector3(60.f, 0.f, 0.f),
                           core::math::Quaternion(), 0.2f);
    const Vector3 kinV = phys.getBodyLinearVelocity(kin);
    CHECK(near(kinV.x, 300.f, 1.f)); // 60 cm / 0.2 s

    phys.removeBody(dyn);
    phys.removeBody(kin);
}

// Ragdoll joint wiring: switching a character to a ragdoll enables body:set_dynamic and
// enables the constraint; the constraint must actually tie the two Jolt bodies together (before
// this was a no-op and the limbs came apart independently).
TEST_CASE(ragdoll_swing_twist_constraint_holds_bodies) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    const Vector3 base(20000.f, 20000.f, 5000.f);
    const auto a = phys.createBox({10.f, 10.f, 10.f}, base, core::math::Quaternion(),
                                  physics::MotionType::Dynamic, physics::Layer::Moving);
    const auto b = phys.createBox({10.f, 10.f, 10.f}, base + Vector3(50.f, 0.f, 0.f),
                                  core::math::Quaternion(),
                                  physics::MotionType::Dynamic, physics::Layer::Moving);
    CHECK(a != physics::INVALID_BODY);
    CHECK(b != physics::INVALID_BODY);
    const auto joint = phys.createSwingTwistConstraint(
        a, b, base + Vector3(50.f, 0.f, 0.f), {0.f, 1.f, 0.f}, {1.f, 0.f, 0.f},
        0.5f, 0.5f, -0.5f, 0.5f);
    CHECK(joint != physics::INVALID_CONSTRAINT);
    phys.addBodyImpulse(a, {0.f, 0.f, 5000.f});
    for (int i = 0; i < 30; ++i) phys.step(1.f / 60.f);
    Vector3 ap, bp;
    core::math::Quaternion ar, br;
    phys.getBodyTransform(a, ap, ar);
    phys.getBodyTransform(b, bp, br);
    const float dist = (ap - bp).length();
    CHECK(dist > 45.f && dist < 55.f);
    phys.setConstraintEnabled(joint, false);
    phys.removeConstraint(joint);
    phys.removeBody(a);
    phys.removeBody(b);
}

// enable_constraint treats a missing/@world body reference as a null body: that side of the joint
// is attached to the world. In this port Jolt has no single-
// body constraint, so the null side maps to a static EmptyShape anchor. Verify both the world
// anchor path and the world-world rejection.
TEST_CASE(world_anchored_constraint_pins_dynamic_body) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    const Vector3 base(30000.f, 30000.f, 5000.f);
    const auto b = phys.createBox({10.f, 10.f, 10.f}, base, core::math::Quaternion(),
                                  physics::MotionType::Dynamic, physics::Layer::Moving);
    CHECK(b != physics::INVALID_BODY);
    CHECK(phys.createPointConstraint(physics::INVALID_BODY, physics::INVALID_BODY, base)
          == physics::INVALID_CONSTRAINT);
    const auto joint = phys.createPointConstraint(physics::INVALID_BODY, b, base);
    CHECK(joint != physics::INVALID_CONSTRAINT);
    for (int i = 0; i < 30; ++i) phys.step(1.f / 60.f);
    Vector3 bp;
    core::math::Quaternion br;
    phys.getBodyTransform(b, bp, br);
    const float dist = (bp - base).length();
    CHECK(dist < 1.f); // gravity would have dropped it ~120 cm without the world anchor
    phys.removeConstraint(joint);
    phys.removeBody(b);
}

// Collision class matrix + per-body group/collides_with filter: collision requires both bodies
// to accept each other's class and group masks.
TEST_CASE(body_collision_class_and_group_filters) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    const Vector3 base(40000.f, 40000.f, 5000.f);
    const auto a = phys.createBox({10.f, 10.f, 10.f}, base, core::math::Quaternion(),
                                  physics::MotionType::Dynamic, physics::Layer::Moving);
    const auto b = phys.createBox({10.f, 10.f, 10.f}, base + Vector3(5.f, 0.f, 0.f),
                                  core::math::Quaternion(),
                                  physics::MotionType::Dynamic, physics::Layer::Moving);
    CHECK(a != physics::INVALID_BODY);
    CHECK(b != physics::INVALID_BODY);
    CHECK(phys.collisionFiltersAllow(a, b)); // default classes/groups collide

    // A accepts class 1 only; B starts in class 2 and accepts class 1, so mutual consent holds.
    physics::BodyCollisionFilter fa;
    fa.ownClasses = 1ull << 1;
    fa.collidesWithClasses = 1ull << 2;
    physics::BodyCollisionFilter fb;
    fb.ownClasses = 1ull << 2;
    fb.collidesWithClasses = 1ull << 1;
    fa.hasGroups = fb.hasGroups = true;
    phys.setBodyCollisionFilter(a, fa);
    phys.setBodyCollisionFilter(b, fb);
    CHECK(phys.collisionFiltersAllow(a, b));

    // B stops accepting A's class.
    fb.collidesWithClasses = 1ull << 3;
    phys.setBodyCollisionFilter(b, fb);
    CHECK(!phys.collisionFiltersAllow(a, b));

    // Group consent is separate from class consent.
    fb.collidesWithClasses = 1ull << 1;
    fb.ownGroupBit = 1u << 4;
    fb.collidesWithGroups = 1u << 5;
    physics::BodyCollisionFilter fa2 = fa;
    fa2.ownGroupBit = 1u << 5;
    fa2.collidesWithGroups = 1u << 4;
    phys.setBodyCollisionFilter(a, fa2);
    phys.setBodyCollisionFilter(b, fb);
    CHECK(phys.collisionFiltersAllow(a, b));
    fa2.collidesWithGroups = 1u << 6;
    phys.setBodyCollisionFilter(a, fa2);
    CHECK(!phys.collisionFiltersAllow(a, b));

    // Ragdoll corpse rule: limbs of ONE corpse use their authored group masks even though the
    // ragdoll/ragdoll class pair is disabled; another corpse keeps using the class matrix and stays
    // non-colliding with the first.
    physics::BodyCollisionFilter ragA;
    ragA.ownClasses = 1ull << 1;
    ragA.collidesWithClasses = 1ull; // default class only: classic ragdoll/ragdoll rejected
    ragA.hasGroups = true;
    ragA.ownerUnit = 100;
    ragA.ownGroupBit = 1u << 8; // torso: group 8
    ragA.collidesWithGroups = (1u << 4) | (1u << 6);
    physics::BodyCollisionFilter ragB;
    ragB.ownClasses = 1ull << 1;
    ragB.collidesWithClasses = 1ull;
    ragB.hasGroups = true;
    ragB.ownerUnit = 100;
    ragB.ownGroupBit = 1u << 4; // forearm: group 4
    ragB.collidesWithGroups = 1u << 8;
    phys.setBodyCollisionFilter(a, ragA);
    phys.setBodyCollisionFilter(b, ragB);
    CHECK(phys.collisionFiltersAllow(a, b)); // same corpse, authored pair agrees

    ragB.ownerUnit = 101;
    phys.setBodyCollisionFilter(b, ragB);
    CHECK(!phys.collisionFiltersAllow(a, b)); // different corpse: class pair still rejects

    ragB.ownerUnit = 100;
    ragB.ownGroupBit = 1u << 20;
    phys.setBodyCollisionFilter(b, ragB);
    CHECK(!phys.collisionFiltersAllow(a, b)); // same corpse, wrong limb group

    // Verify Jolt actually consults the group filter: a fast box passes through a filtered-off
    // box, but shoves an unfiltered one.
    {
        const Vector3 p(41000.f, 40000.f, 5000.f);
        const auto mover = phys.createBox({10.f, 10.f, 10.f}, p, core::math::Quaternion(),
                                          physics::MotionType::Dynamic, physics::Layer::Moving);
        const auto target = phys.createBox({10.f, 10.f, 10.f}, p + Vector3(30.f, 0.f, 0.f),
                                           core::math::Quaternion(),
                                           physics::MotionType::Dynamic, physics::Layer::Moving);
        physics::BodyCollisionFilter moverF;
        moverF.ownClasses = 1ull << 1;
        moverF.collidesWithClasses = 1ull << 1;
        physics::BodyCollisionFilter targetF;
        targetF.ownClasses = 1ull << 2;
        targetF.collidesWithClasses = 1ull << 2;
        phys.setBodyCollisionFilter(mover, moverF);
        phys.setBodyCollisionFilter(target, targetF);
        phys.setBodyVelocity(mover, {500.f, 0.f, 0.f}, {0.f, 0.f, 0.f});
        for (int i = 0; i < 15; ++i) phys.step(1.f / 60.f);
        Vector3 tp; core::math::Quaternion tr;
        phys.getBodyTransform(target, tp, tr);
        CHECK(std::abs(tp.x - (p.x + 30.f)) < 0.5f);

        const auto c = phys.createBox({10.f, 10.f, 10.f}, p + Vector3(0.f, 200.f, 0.f),
                                      core::math::Quaternion(),
                                      physics::MotionType::Dynamic, physics::Layer::Moving);
        const auto d = phys.createBox({10.f, 10.f, 10.f}, p + Vector3(30.f, 200.f, 0.f),
                                      core::math::Quaternion(),
                                      physics::MotionType::Dynamic, physics::Layer::Moving);
        phys.setBodyCollisionFilter(c, moverF);
        phys.setBodyCollisionFilter(d, targetF);
        // Make them mutually accept each other.
        moverF.collidesWithClasses = 1ull << 2;
        targetF.collidesWithClasses = 1ull << 1;
        phys.setBodyCollisionFilter(c, moverF);
        phys.setBodyCollisionFilter(d, targetF);
        phys.setBodyVelocity(c, {500.f, 0.f, 0.f}, {0.f, 0.f, 0.f});
        for (int i = 0; i < 15; ++i) phys.step(1.f / 60.f);
        Vector3 dp; core::math::Quaternion dr;
        phys.getBodyTransform(d, dp, dr);
        CHECK(dp.x > p.x + 30.f + 1.f);

        // Same-owner grouped limbs collide through the group masks despite the disabled
        // ragdoll/ragdoll class pair; a different owner's limb with identical groups passes through.
        const Vector3 q = p + Vector3(0.f, 400.f, 0.f);
        const auto e = phys.createBox({10.f, 10.f, 10.f}, q, core::math::Quaternion(),
                                      physics::MotionType::Dynamic, physics::Layer::Moving);
        const auto f = phys.createBox({10.f, 10.f, 10.f}, q + Vector3(30.f, 0.f, 0.f),
                                      core::math::Quaternion(),
                                      physics::MotionType::Dynamic, physics::Layer::Moving);
        phys.setBodyCollisionFilter(e, ragA);
        physics::BodyCollisionFilter ragF = ragB;
        ragF.ownerUnit = 100;
        ragF.ownGroupBit = 1u << 4;
        ragF.collidesWithGroups = 1u << 8;
        phys.setBodyCollisionFilter(f, ragF);
        phys.setBodyVelocity(e, {500.f, 0.f, 0.f}, {0.f, 0.f, 0.f});
        for (int i = 0; i < 15; ++i) phys.step(1.f / 60.f);
        Vector3 fp; core::math::Quaternion fr;
        phys.getBodyTransform(f, fp, fr);
        CHECK(fp.x > q.x + 30.f + 1.f); // same corpse limb collision works

        const Vector3 r = q + Vector3(0.f, 200.f, 0.f);
        const auto g = phys.createBox({10.f, 10.f, 10.f}, r, core::math::Quaternion(),
                                      physics::MotionType::Dynamic, physics::Layer::Moving);
        const auto h = phys.createBox({10.f, 10.f, 10.f}, r + Vector3(30.f, 0.f, 0.f),
                                      core::math::Quaternion(),
                                      physics::MotionType::Dynamic, physics::Layer::Moving);
        physics::BodyCollisionFilter ragG = ragA;
        ragG.ownerUnit = 200;
        physics::BodyCollisionFilter ragH = ragF;
        ragH.ownerUnit = 201;
        phys.setBodyCollisionFilter(g, ragG);
        phys.setBodyCollisionFilter(h, ragH);
        phys.setBodyVelocity(g, {500.f, 0.f, 0.f}, {0.f, 0.f, 0.f});
        for (int i = 0; i < 15; ++i) phys.step(1.f / 60.f);
        Vector3 hp; core::math::Quaternion hr;
        phys.getBodyTransform(h, hp, hr);
        CHECK(std::abs(hp.x - (r.x + 30.f)) < 0.5f); // different corpse ignored

        phys.removeBody(mover);
        phys.removeBody(target);
        phys.removeBody(c);
        phys.removeBody(d);
        phys.removeBody(e);
        phys.removeBody(f);
        phys.removeBody(g);
        phys.removeBody(h);
    }

    phys.removeBody(a);
    phys.removeBody(b);
}

TEST_CASE(physics_mover_kick_and_contact_force_flags_clean_up) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;
    const Vector3 base(48000.f, 40000.f, 5000.f);
    const auto body = phys.createBox({10.f, 10.f, 10.f}, base, core::math::Quaternion(),
                                     physics::MotionType::Dynamic, physics::Layer::Moving);
    CHECK(body != physics::INVALID_BODY);
    if (body == physics::INVALID_BODY) return;

    CHECK(near(phys.bodyMoverKickVelocity(body), 0.f));
    phys.setBodyMoverKickVelocity(body, 85.5f);
    CHECK(near(phys.bodyMoverKickVelocity(body), 85.5f));
    phys.setBodyMoverKickVelocity(body, 0.f);
    CHECK(near(phys.bodyMoverKickVelocity(body), 0.f));
    phys.setBodyMoverKickVelocity(body, 42.f);

    CHECK(!phys.bodyMoverContactForce(body));
    phys.setBodyMoverContactForce(body, true);
    CHECK(phys.bodyMoverContactForce(body));

    phys.removeBody(body);
    CHECK(near(phys.bodyMoverKickVelocity(body), 0.f));
    CHECK(!phys.bodyMoverContactForce(body));
}

TEST_CASE(physics_mover_contact_events_drain_and_drop_removed_bodies) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;
    const Vector3 base(49000.f, 40000.f, 5000.f);
    const auto body = phys.createBox({10.f, 10.f, 10.f}, base, core::math::Quaternion(),
                                     physics::MotionType::Dynamic, physics::Layer::Moving);
    CHECK(body != physics::INVALID_BODY);
    if (body == physics::INVALID_BODY) return;

    (void)phys.drainMoverContactEvents();
    physics::MoverContactEvent event;
    event.body = body;
    event.ownerToken = 77ull;
    event.position = {1.f, 2.f, 3.f};
    event.normal = {1.f, 0.f, 0.f};
    event.collisionVelocity = {20.f, 0.f, 0.f};
    event.moverVelocity = {30.f, 0.f, 0.f};
    event.bodyVelocity = {20.f, 0.f, 5.f};
    phys.recordMoverContact(event);

    auto events = phys.drainMoverContactEvents();
    CHECK_EQ(events.size(), size_t(1));
    if (events.size() == 1) {
        CHECK_EQ(events[0].body, body);
        CHECK_EQ(events[0].ownerToken, 77ull);
        CHECK(near(events[0].position.x, 1.f));
        CHECK(near(events[0].position.y, 2.f));
        CHECK(near(events[0].position.z, 3.f));
        CHECK(near(events[0].normal.x, 1.f));
        CHECK(near(events[0].collisionVelocity.x, 20.f));
        CHECK(near(events[0].moverVelocity.x, 30.f));
        CHECK(near(events[0].bodyVelocity.z, 5.f));
    }
    CHECK(phys.drainMoverContactEvents().empty());

    phys.recordMoverContact(event);
    phys.removeBody(body);
    CHECK(phys.drainMoverContactEvents().empty());
}
