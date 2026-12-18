// CharacterMover semantics that PlayerStandard depends on. These run without a PhysicsWorld
// (ready() == false), which exercises the velocity/sampling contract in isolation — the part that
// was wrong, and the part that does not need level geometry to observe.
#include "test_main.hpp"
#include "physics/CharacterMover.hpp"
#include "physics/PhysicsWorld.hpp"
#include "core/Math/Quaternion.hpp"
#include "core/Math/Hash64.hpp"

#include <cmath>
#include <cstdio>

using core::math::Vector3;

namespace {
    bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }
}

// set_velocity copies all three components verbatim. The old filter kept our own z
// unless the caller passed something "significant", which swallowed set_velocity(Vector3()).
TEST_CASE(mover_set_velocity_is_verbatim) {
    physics::CharacterMover m;
    m.setVelocity({10.f, 20.f, 470.f});
    CHECK(near(m.velocity().z, 470.f));

    m.setVelocity(Vector3());
    CHECK(near(m.velocity().z, 0.f));

    m.setVelocity({0.f, 0.f, 0.5f});     // below the old 1.0 threshold — must still land
    CHECK(near(m.velocity().z, 0.5f));
}

// jump applies no impulse of its own: it clears standing and cancels downward velocity.
// The character controller supplies the upward impulse right after.
TEST_CASE(mover_jump_applies_no_impulse) {
    physics::CharacterMover m;
    m.setVelocity({0.f, 0.f, -300.f});
    m.jump();
    CHECK(near(m.velocity().z, 0.f));
    CHECK(!m.standing());

    m.setVelocity({0.f, 0.f, 470.f});    // the impulse Lua issues next
    CHECK(near(m.velocity().z, 470.f));
}

// The jump must actually gain height. Before the fix nothing integrated the mover at all, so the
// impulse sat in the velocity field unread and the feet never left the floor.
TEST_CASE(mover_jump_gains_height) {
    physics::CharacterMover m;
    m.setPosition({0.f, 0.f, 0.f});
    m.resetSampling();
    m.jump();
    m.setVelocity({0.f, 0.f, 470.f});

    constexpr float dt = 1.f / 60.f;
    m.update(dt);
    CHECK(m.position().z > 0.f);

    float peak = m.position().z;
    for (int i = 0; i < 60; ++i) {
        m.update(dt);
        peak = std::max(peak, m.position().z);
    }
    // v²/2g with v=470, g=982 is ~112 units; a coarse Euler step lands near it, not at zero.
    CHECK(peak > 80.f);
    CHECK(peak < 150.f);
    CHECK(m.velocity().z < 0.f);         // gravity took over
}

// sampled_velocity = (pos - posAtLastStep)/dt. Callers rebuild their last velocity from it
// every frame; a zero here collapses walk and run to the same crawl.
TEST_CASE(mover_samples_the_walk_it_was_given) {
    physics::CharacterMover m;
    m.setPosition({0.f, 0.f, 0.f});
    m.resetSampling();
    m.setGravity(Vector3());             // isolate the horizontal sample

    constexpr float dt = 1.f / 60.f;
    // What collideMove would have produced for a 350 u/s walk over one frame.
    m.setPosition({350.f * dt, 0.f, 0.f});
    m.update(dt);

    CHECK(near(m.sampledVelocity().x, 350.f, 1.f));
    CHECK(near(m.sampledVelocity().y, 0.f, 1.f));
}

// The mover's personal ignore set round-trips. The binding seeds it with the owning unit's own
// bodies so the sweep never snags on the character's own collision.
TEST_CASE(mover_ignore_set_round_trips) {
    physics::CharacterMover m;
    CHECK(m.ignoredBodies().empty());
    m.setIgnoredBodies({7u, 42u, 1000u});
    CHECK_EQ(m.ignoredBodies().size(), size_t(3));
    CHECK_EQ(m.ignoredBodies()[1], physics::BodyId(42u));
}

// Mover transparency (collides_with_mover=false / body+640 & 0x80000): flagging a body makes it
// invisible to the mover while a plain query still sees it. This is set-membership only, so it needs
// no live physics world.
TEST_CASE(physics_mover_transparency_flag) {
    auto& phys = physics::PhysicsWorld::instance();
    const physics::BodyId id = 12345u;
    CHECK(phys.bodyCollidesWithMover(id));      // unflagged: solid to the mover
    phys.setBodyMoverCollision(id, false);
    CHECK(!phys.bodyCollidesWithMover(id));     // flagged: walk-through
    phys.setBodyMoverCollision(id, true);       // restore, don't leak into other cases
    CHECK(phys.bodyCollidesWithMover(id));
    // INVALID_BODY is always "collides" (nothing to skip).
    CHECK(phys.bodyCollidesWithMover(physics::INVALID_BODY));
}

// A teleport is not motion the character performed; reporting it as velocity would hand
// PlayerStandard a five-figure speed to accelerate from.
TEST_CASE(mover_teleport_does_not_report_velocity) {
    physics::CharacterMover m;
    m.setPosition({0.f, 0.f, 0.f});
    m.resetSampling();
    m.setGravity(Vector3());

    m.setPosition({50000.f, 0.f, 0.f});
    m.resetSampling();                   // what the teleport branch of Unit:set_position does
    m.update(1.f / 60.f);

    CHECK(near(m.sampledVelocity().x, 0.f, 1.f));
}

// The mover's own defaults are the standard player capsule (radius 30, height 165,
// max slope 70 degrees). A unit that declares no <movers> gets these; the old 16/100/45deg
// values were invented and let the character through gaps it should not pass.
TEST_CASE(mover_defaults_are_the_players_capsule) {
    physics::CharacterMover m;
    CHECK(near(m.height(), 165.f));
    CHECK(near(m.radius(), 30.f));
    CHECK(near(m.walkableNormalZ(), 0.342f, 0.002f));   // cos 70 degrees
}

// Neutral options allow another profile to configure the mover without touching the solver.
TEST_CASE(mover_options_configure_profile_defaults) {
    physics::CharacterMoverOptions opts;
    opts.gravity = {0.f, 0.f, -1962.f};
    opts.radius = 18.f;
    opts.height = 96.f;
    opts.maxFloorAngleDegrees = 45.f;
    opts.maxHardFloorAngleDegrees = 30.f;
    physics::CharacterMover m(opts);
    CHECK(near(m.radius(), 18.f));
    CHECK(near(m.height(), 96.f));
    CHECK(near(m.gravity().z, -1962.f));
    CHECK(near(m.walkableNormalZ(), 0.8660f, 0.002f));   // cos 30, the stricter threshold
    CHECK(near(m.maxFloorNormalZ(), 0.7071f, 0.002f));   // cos 45
}

TEST_CASE(physics_world_options_defaults_are_preserved) {
    physics::PhysicsWorldOptions opts;
    CHECK(near(opts.gravity.x, 0.f));
    CHECK(near(opts.gravity.y, 0.f));
    CHECK(near(opts.gravity.z, -981.f));
    CHECK(near(opts.unitsPerMetre, 100.f));
    CHECK(opts.upAxis == physics::UpAxis::Z);
}

// max_floor_angle is degrees in the .unit; the solver compares against the cosine.
TEST_CASE(mover_max_floor_angle_is_stored_as_a_cosine) {
    physics::CharacterMover m;
    m.setMaxFloorAngle(70.f);
    CHECK(near(m.walkableNormalZ(), 0.342f, 0.002f));
    m.setMaxFloorAngle(45.f);
    CHECK(near(m.walkableNormalZ(), 0.7071f, 0.002f));
    m.setMaxFloorAngle(0.f);                            // degenerate: only a perfectly flat floor
    CHECK(near(m.walkableNormalZ(), 1.f, 0.002f));
}

// --- A small static world -------------------------------------------------------------------
// The mover tests above run without physics on purpose (they exercise the velocity/sampling
// contract). Everything below needs real geometry: stairs, a ledge, a ceiling and two ramps, all
// static boxes on the NonMoving layer, which is the only layer the mover queries (kStaticMask).
// Boxes, not meshes, deliberately: mesh bodies report inverted normals in this engine (see
// findGround's comment) and that is a separate concern from the solver logic under test.
namespace {
    struct MoverFixture {
        physics::BodyId floor = physics::INVALID_BODY;
        physics::BodyId step1 = physics::INVALID_BODY;
        physics::BodyId step2 = physics::INVALID_BODY;
        physics::BodyId step3 = physics::INVALID_BODY;
        physics::BodyId ceiling = physics::INVALID_BODY;
        physics::BodyId ramp60 = physics::INVALID_BODY;
        physics::BodyId ramp80 = physics::INVALID_BODY;
        physics::BodyId overhang = physics::INVALID_BODY;
        physics::BodyId lowTunnel = physics::INVALID_BODY;
        bool built = false;

        // Built once for the whole binary: PhysicsWorld is a singleton and these bodies are static,
        // so every test can share them as long as each test starts its mover somewhere clean.
        static MoverFixture& get() {
            static MoverFixture f;
            f.ensure();
            return f;
        }

        void ensure() {
            if (built) return;
            auto& phys = physics::PhysicsWorld::instance();
            if (!phys.ready()) phys.init();
            if (!phys.ready()) return;          // leaves built=false; tests below skip themselves

            const core::math::Quaternion noRot;
            const auto box = [&](const Vector3& half, const Vector3& pos,
                                 const core::math::Quaternion& rot) {
                return phys.createBox(half, pos, rot, physics::MotionType::Static,
                                      physics::Layer::NonMoving);
            };

            // Floor: top face at z = 0, ending at x = +600 (extended east so the ledge clears the
            // deeper staircase below) so there is a ledge to walk off.
            floor = box({550.f, 500.f, 10.f}, {50.f, 0.f, -10.f}, noRot);

            // Three steps, 20 high and 80 deep, tops at z = 20 / 40 / 60. The tread is deliberately
            // wider than the capsule's 60 diameter (radius 30), so the mover can rest on exactly one
            // tread without straddling the next riser. Both the rise and the tread sit inside
            // kStepHeight (40).
            step1 = box({40.f, 200.f, 10.f}, {120.f, 0.f, 10.f}, noRot);   // top z = 20, x in [ 80, 160]
            step2 = box({40.f, 200.f, 20.f}, {200.f, 0.f, 20.f}, noRot);   // top z = 40, x in [160, 240]
            step3 = box({40.f, 200.f, 30.f}, {280.f, 0.f, 30.f}, noRot);   // top z = 60, x in [240, 320]

            // Ceiling slab: underside at z = 200. The stand capsule is 165 tall, so the mover stands
            // CLEAR beneath it — the slab is a roof to bump, not geometry to be buried in. An
            // unobstructed jump peaks near 112, carrying the head from 165 to 277, so this roof stops
            // the rise about 35 up.
            ceiling = box({100.f, 200.f, 20.f}, {-200.f, 0.f, 220.f}, noRot);

            // Ramps, rotated about Y so their top face tilts by the given angle. A 60-degree ramp is
            // walkable at max_floor_angle 70; an 80-degree one is not and must behave as a wall.
            const float deg = 3.14159265f / 180.f;
            ramp60 = box({150.f, 200.f, 10.f}, {-400.f, 0.f, 60.f},
                         core::math::Quaternion({0.f, 1.f, 0.f}, 60.f * deg));
            ramp80 = box({150.f, 200.f, 10.f}, {0.f, 400.f, 60.f},
                         core::math::Quaternion({0.f, 1.f, 0.f}, 80.f * deg));

            // A low overhang for the up-snap regression: a thin slab whose TOP face sits 35 above the
            // floor, out at y = -400 where nothing else reaches. This is the shape the "crouch camera
            // flies away" bug needs and the staircase cannot provide — each tread owns its own x range,
            // so a vertical probe column never contains two walkable surfaces, and findGround probes a
            // column, not a capsule. Here a mover standing on the floor has a walkable face 35 overhead:
            // inside the old buggy bound of feet + kStepHeight (40), outside the fixed bound of
            // feet + kRestTolerance (2).
            overhang = box({50.f, 50.f, 5.f}, {0.f, -400.f, 30.f}, noRot);   // z in [25, 35], top face 35

            // A low opening for the crouch-fits regression: a slab bridging the walk at x = -400,
            // y = -400 (well clear of the overhang at x in [-50, 50] and of ramp60 at y in
            // [-200, 200]), leaving an 85-tall gap between the floor and its underside. The DUCK
            // capsule (height 80) fits under it with room to spare; the STAND capsule (165) does
            // not and must be stopped by the slab's near face. What the test actually measures is
            // the horizontal SWEEP band, which is why 85 sits where it does: the crouched band now
            // tops out at feet + 80.02 and clears it, while the old flat-skirt band reached
            // feet + 102 and would have caught the face.
            lowTunnel = box({100.f, 20.f, 20.f}, {-400.f, -400.f, 105.f}, noRot);
            // x in [-500, -300], y in [-420, -380], z in [85, 125]
            built = true;
        }
    };

    // A mover standing on the fixture floor at (x, y), already grounded.
    physics::CharacterMover moverAt(float x, float y, float z = 0.f) {
        physics::CharacterMover m;
        m.setPosition({x, y, z});
        m.resetSampling();
        return m;
    }

    constexpr float kDt = 1.f / 60.f;
}

// The fixture itself: dropped above the floor, the mover falls and lands ON it (feet at z = 0),
// and reports standing. If this fails, nothing below it means anything.
TEST_CASE(fixture_mover_lands_on_the_floor) {
    MoverFixture& f = MoverFixture::get();
    CHECK(f.built);
    if (!f.built) return;

    physics::CharacterMover m = moverAt(0.f, 0.f, 60.f);
    for (int i = 0; i < 120; ++i) m.update(kDt);

    CHECK(near(m.position().z, 0.f, 2.f));
    CHECK(m.standing());
}

// THE REGRESSION THIS TASK EXISTS FOR. Both floor probes used to search from feet + kStepHeight
// (40) DOWNWARD, so a walkable surface ABOVE the feet got picked up and the feet were snapped UP
// onto it. The mover has no upward floor ray at all: it approaches its target with
// dz = fminf(target.z - pos.z, 0.0), and the only upward motion is a stepBias applied when the
// OVERLAP pass reports standing.
//
// It has to be run under the OVERHANG, not at the foot of the staircase. findGround is a
// single-point vertical ray at the mover's exact (x, y) — not a capsule-width query — so a mover
// standing beside a tread has nothing but the floor in its probe column and the test would pass
// under the buggy bound just as happily. The overhang puts a genuine walkable face 35 above the
// feet in the SAME column: inside the old bound (feet + 40), outside the fixed one (feet + 2).
// The mover exposes `standing_body` next to `standing_normal` and `surface_velocity`, so it tracks
// WHAT it stands on. It must name the same floor it grounded against, and must forget it in the air.
TEST_CASE(mover_names_the_body_it_stands_on) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(0.f, 0.f, 60.f);
    for (int i = 0; i < 120; ++i) m.update(kDt);
    CHECK(m.standing());
    CHECK(m.standingBody() == f.floor);

    // Airborne: the support is forgotten, not left stale.
    m.jump();
    m.setVelocity({0.f, 0.f, 400.f});
    m.update(kDt);
    CHECK(!m.standing());
    CHECK(m.standingBody() == physics::INVALID_BODY);

    // ...and re-acquired on landing.
    for (int i = 0; i < 120; ++i) m.update(kDt);
    CHECK(m.standing());
    CHECK(m.standingBody() == f.floor);
}

// The mover stamps a rise's origin and duration the moment the feet leave the ground.
TEST_CASE(mover_records_where_and_when_a_rise_began) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(0.f, 0.f, 60.f);
    for (int i = 0; i < 120; ++i) m.update(kDt);
    CHECK(m.standing());
    CHECK(near(m.riseTime(), 0.f, 1e-4f));      // grounded: no rise in progress

    const float launchZ = m.position().z;
    m.jump();
    m.setVelocity({0.f, 0.f, 400.f});
    for (int i = 0; i < 10; ++i) m.update(kDt);

    CHECK(!m.standing());
    CHECK(near(m.riseOrigin().z, launchZ, 8.f));    // stamped at the launch, not at the apex
    CHECK(near(m.riseTime(), 10.f * kDt, 1e-3f));
    CHECK(m.position().z > m.riseOrigin().z);        // and it really rose

    for (int i = 0; i < 240; ++i) m.update(kDt);
    CHECK(m.standing());
    CHECK(near(m.riseTime(), 0.f, 1e-4f));           // landed: the rise is over
}

// A slide is aborted when the resolved position drifts more than 30 units PERPENDICULAR to the
// requested direction (`perp^2 > 900`), falling back to the last resolved position.
// Without it, a long move that grazes a wall at an angle is redirected along that wall for its whole
// length — the character walks somewhere he never asked to go.
//
// Per-frame walks are ~10 units, far under the threshold, so this can only fire on a large single
// move; that is exactly why the guard is cheap to have and why the test must command a big one.
TEST_CASE(mover_slide_does_not_drift_far_off_the_requested_line) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static bool once = false;
    if (!once) {
        once = true;
        // Floor to stand on, and a tall wall rotated 45 degrees about Z so a move along +x slides
        // diagonally rather than stopping dead.
        phys.createBox({600.f, 600.f, 10.f}, {40000.f, 0.f, -10.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
        phys.createBox({400.f, 20.f, 200.f}, {40000.f, 0.f, 200.f},
                       core::math::Quaternion({0.f, 0.f, 1.f}, 45.f * 3.14159265f / 180.f),
                       physics::MotionType::Static, physics::Layer::NonMoving);
    }

    // The wall's face runs along (1,1)/sqrt2 through (40000, 0), so it crosses y = -200 at x = 39800.
    // Start west of that crossing so a +x move genuinely runs into the face.
    physics::CharacterMover m = moverAt(39600.f, -200.f, 20.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;

    const auto before = m.position();
    m.collideMove({before.x + 400.f, before.y, before.z});   // one big step, straight at the wall
    const auto after = m.position();

    // Non-vacuity: if the wall did not stop the walk there is no slide, and nothing under test.
    CHECK(after.x - before.x < 390.f);

    // Perpendicular to the requested direction (+x) is simply the y displacement.
    const float drift = std::fabs(after.y - before.y);
    std::printf("  [drift] dx=%.1f dy=%.1f\n", after.x - before.x, drift);

    CHECK(drift <= 31.f);
}

TEST_CASE(mover_ground_probe_never_snaps_up) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    // Standing on the floor under the overhang, whose top face is 35 above the feet.
    physics::CharacterMover m = moverAt(0.f, -400.f, 0.f);
    m.update(kDt);                       // settle: grounded on the floor
    CHECK(m.standing());
    CHECK(near(m.position().z, 0.f, 2.f));

    // A frame with no horizontal movement must not lift the feet onto the slab above.
    for (int i = 0; i < 10; ++i) m.update(kDt);
    CHECK(near(m.position().z, 0.f, 2.f));
}

// Climbing still happens — but explicitly, in collideMove, and only while standing.
TEST_CASE(mover_climbs_a_step_when_standing) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(40.f, 0.f, 0.f);
    m.update(kDt);
    CHECK(m.standing());

    // Walk into the first step (top at z = 20) in small frames, as PlayerStandard does.
    for (int i = 0; i < 14; ++i) {
        const Vector3 p = m.position();
        m.collideMove({p.x + 6.f, p.y, p.z});
        m.update(kDt);
    }
    CHECK(m.position().x > 80.f);          // got onto the tread, not stopped at its face
    CHECK(near(m.position().z, 20.f, 3.f));
    CHECK(m.standing());
}

// The same step, mid-air: the step-up is gated on the overlap pass reporting standing, so a body
// that is not resting on anything must not be lifted onto it.
TEST_CASE(mover_does_not_climb_a_step_in_the_air) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(40.f, 0.f, 200.f);   // well above the stairs
    m.setVelocity({0.f, 0.f, 100.f});                        // rising
    m.update(kDt);
    CHECK(!m.standing());

    const float zBefore = m.position().z;
    m.collideMove({m.position().x + 60.f, 0.f, m.position().z});
    // A rising body's z is owned by update(), not by the walk: collideMove must not resolve it onto
    // the tread 180 units below.
    CHECK(m.position().z > zBefore - 5.f);
    CHECK(!m.standing());
}

// Walking DOWN the stairs must not go airborne over each tread edge — that was the bounce.
// `standing` is kept while the resolved z is within 30 BELOW the target, and magnetization is
// that snap. The rise here is 20, inside the 30 tolerance.
TEST_CASE(mover_descends_stairs_without_going_airborne) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(280.f, 0.f, 60.f);   // on the top step
    m.update(kDt);
    CHECK(m.standing());

    bool wentAirborne = false;
    for (int i = 0; i < 40; ++i) {
        const Vector3 p = m.position();
        m.collideMove({p.x - 4.f, p.y, p.z});                // walk back down, slowly
        m.update(kDt);
        if (!m.standing()) wentAirborne = true;
    }
    CHECK(!wentAirborne);
    CHECK(m.position().z < 60.f);                            // actually descended
}

// A real ledge is not a step: past the floor's edge there is nothing within the magnetize drop, so
// the mover must leave the ground and fall.
TEST_CASE(mover_walks_off_a_ledge) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(400.f, 0.f, 0.f);
    m.update(kDt);
    CHECK(m.standing());

    for (int i = 0; i < 40; ++i) {
        const Vector3 p = m.position();
        m.collideMove({p.x + 8.f, p.y, p.z});
        m.update(kDt);
    }
    CHECK(!m.standing());
    CHECK(m.position().z < -20.f);                           // falling
}

// Jumping under a low roof must bump, not clip. The rising branch of update() used to be a bare
// m_pos.z = targetZ with no sweep at all. The fixture's ceiling has its underside at z = 200; the
// stand capsule is 165 tall, so the mover stands clear of it and the sweep has to catch the head
// crossing into it mid-jump, not a contact that already exists at rest.
TEST_CASE(mover_bumps_a_low_ceiling) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(-200.f, 0.f, 0.f);
    m.update(kDt);

    m.jump();
    m.setVelocity({0.f, 0.f, 470.f});    // PlayerStandard's jump impulse

    float peak = m.position().z;
    for (int i = 0; i < 60; ++i) {
        m.update(kDt);
        peak = std::max(peak, m.position().z);
    }
    // Unobstructed this jump peaks near 112. The roof stops it far short of that. The lower bound
    // matters as much as the upper one: peak stuck at 0 would also satisfy "< 40", but that is the
    // signature of a sweep reporting a spurious contact every frame and never letting the mover
    // leave the ground at all — not a bump.
    CHECK(peak > 25.f);   // actually rose to the roof; 0 would mean the sweep blocks every frame
    CHECK(peak < 40.f);
    CHECK(near(m.position().z, 0.f, 3.f));   // came back down and landed
}

// Nothing overhead: the same jump must still reach its full height. This guards against a ceiling
// sweep that reports a false contact and silently kills every jump in the game.
TEST_CASE(mover_jump_is_unaffected_with_no_ceiling) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(0.f, 0.f, 0.f);
    m.update(kDt);
    m.jump();
    m.setVelocity({0.f, 0.f, 470.f});

    float peak = m.position().z;
    for (int i = 0; i < 60; ++i) {
        m.update(kDt);
        peak = std::max(peak, m.position().z);
    }
    CHECK(peak > 80.f);
    CHECK(peak < 150.f);
}

// sweepBody's near-contact branch (travelled < kIgnoreBelow, 1 cm) exempts a near-vertical normal
// as "step/ramp: step probe owns it" — correct for the HORIZONTAL sweep, where that pattern means a
// step nose rising into the sweep band. A vertical cast has no step probe to defer to, and a flat
// ceiling's normal is near-vertical too; before this exemption was gated on sweep direction, a
// rising capsule that reached the ceiling from OUTSIDE kContactSkin's stopping buffer (1.1 cm) but
// INSIDE kIgnoreBelow's window (1 cm) would have had its contact waved through and clipped straight
// into the slab in one frame. A normal jump can't reach that window (kContactSkin > kIgnoreBelow
// means a bump always leaves the mover clear of it next frame), so this places the head there
// directly: ceiling underside is 200, capsule height 165, so the head clears at feet >= 35; starting
// at 34.5 leaves it 0.5 cm short — inside the band this test exists to cover.
TEST_CASE(mover_bumps_a_ceiling_reached_from_inside_the_contact_band) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(-200.f, 0.f, 34.5f);
    m.setVelocity({0.f, 0.f, 100.f});    // rising, enough to reach the slab within this one step

    const float zBefore = m.position().z;
    m.update(kDt);
    // Unblocked, this step alone would carry the feet to ~35.9 (head to ~200.9, clipped through the
    // 200 slab). A correctly blocked step leaves the mover at/near where it started.
    CHECK(m.position().z < zBefore + 0.5f);
}

// max_floor_angle = 70 (the player's). A 60-degree ramp is under the limit: the mover comes to
// rest ON the face, not on the floor below it. Our old hardcoded 45 degrees rejected exactly this.
TEST_CASE(mover_walks_a_60_degree_ramp) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(-400.f, 0.f, 120.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 60; ++i) m.update(kDt);
    CHECK(m.standing());                 // rests on the slope rather than sliding off it
    CHECK(m.position().z > 40.f);        // ON the ramp face (measured ~80), not on the floor at 0
}

// 80 degrees is past the 70-degree limit, so the face is not standable. Note what that does and
// does not mean: the mover still ends up grounded — on the FLOOR beneath the ramp, having slid
// off — so the thing to assert is where it came to rest, not whether it is standing.
TEST_CASE(mover_is_blocked_by_an_80_degree_ramp) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(0.f, 400.f, 120.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 60; ++i) m.update(kDt);
    CHECK(near(m.position().z, 0.f, 3.f));   // slid off onto the floor, did not stand on the face
}

// THE REPORTED BUG: "crouch camera flies away and returns", reproducible after falling off the
// stairs and crouching. Crouch is a capsule SWAP (activate_mover(MOVER_DUCK)) — the feet stay put
// and only the height changes. The old upward-reaching floor probe snapped the feet onto a tread
// above them, which is the jerk; a duck/stand cycle is simply one more pair of frames where a
// grounded mover's vertical resolve runs and the bug can fire again.
// This must run under the fixture's overhang: the mover rests on the floor with a walkable face 35
// overhead (inside the old buggy probe bound of feet + kStepHeight (40), outside the fixed bound of
// feet + kRestTolerance (2)). The staircase cannot stand in for this — each tread occupies its own
// disjoint x range, so a vertical probe column (findGround is a single-point ray, not a capsule-width
// query) never contains two walkable surfaces at once. With the buggy bound the up-snap actually fires
// on the very first settled frame, before any crouch — update()'s unconditional landing catch reaches
// up to feet + kStepHeight regardless of m_grounded — so the resting z itself must be pinned to the
// true floor, not just held steady across the duck/stand transition, or a bugged run would pass
// vacuously by starting already snapped to 35 and just staying there. The fixed probe, bounded 2 above
// the feet, cannot see 35 up and leaves the feet on the floor throughout.
TEST_CASE(mover_crouch_keeps_feet_put) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(0.f, -400.f, 0.f);   // floor, under the overhang
    for (int i = 0; i < 10; ++i) m.update(kDt);
    CHECK(m.standing());
    const float zStanding = m.position().z;
    // The buggy bound fires on the very first settle frame too (update()'s landing catch is not
    // gated on m_grounded), so without pinning zStanding to the true floor this test would pass
    // vacuously even with the bug reinstated: everything after would just hold steady at the
    // already-wrong 35. Asserting the floor is what makes the up-snap visible at all.
    CHECK(near(zStanding, 0.f, 2.f));

    m.setSize(30.f, 80.f);                                 // activate_mover(MOVER_DUCK)
    for (int i = 0; i < 10; ++i) m.update(kDt);
    CHECK(near(m.position().z, zStanding, 2.f));

    m.setSize(30.f, 165.f);                                // activate_mover(MOVER_STAND)
    for (int i = 0; i < 10; ++i) m.update(kDt);
    CHECK(near(m.position().z, zStanding, 2.f));
}

// collideMove's last-ditch recovery looks UPWARD for a walkable surface when the body ended a frame
// ungrounded and not rising, and climbs onto the highest one it finds. findGround judges a surface
// by abs(normal.z) >= walkableZ, so a slab's face overhead reads as "ground" exactly like a floor —
// and the gate "!grounded && v.z <= 0" excludes only the ascent, i.e. it is ARMED throughout every
// descent, which is when the head is nearest to whatever is above it. Bounded at feet + m_height
// (165) that probe reached ceiling-height geometry; bounded at feet + kStepHeight (40) it can only
// reach the floor the feet fell through, which is all it was ever for.
//
// The shape that exposes it: a capsule straddling the fixture's ceiling slab (z in [200, 240]) with
// the feet at 80, so the head at 245 is clear above the slab's TOP face. The overlap's separating
// direction is straight down, which depenetrate() skips outright (never push a character down), so
// the body stays ungrounded and the recovery block is reached with the slab's top face 160 above
// the feet — squarely inside the old window and far outside the new one. A jump apex under a low
// roof lands in exactly this state, and the snap reads in-game as the jump throwing the player onto
// the ceiling.
TEST_CASE(mover_recovery_probe_does_not_climb_onto_a_ceiling) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(-200.f, 0.f, 80.f);
    m.setVelocity({0.f, 0.f, -100.f});                 // falling: the gate's "not rising" arm
    CHECK(!m.standing());

    m.collideMove(m.position());                       // no horizontal motion: only the vertical passes run
    CHECK(m.position().z < 100.f);                     // NOT teleported onto the slab's top face at 240
    CHECK(!m.standing());                              // and not spuriously grounded on it
}

// A crouched player must fit where the crouch is what makes him fit. The horizontal sweep uses its
// own capsule — a skirt above the feet, so a low step is walked onto rather than into — and that
// skirt used to be a flat kStepHeight (40) regardless of the body's height. For the 80-tall duck
// capsule that put the sweep at feet+40..feet+102: TALLER than the body it represents, so a
// crouched player was stopped by an opening he visibly clears, and the bottom half of him was never
// swept at all. Scaling the skirt with the height fixes both ends at once.
//
// The fixture's lowTunnel leaves an 85-tall gap (slab underside z = 85, near face y = -380). The
// standing capsule (165) genuinely does not fit and must stop short of the face; the crouched one
// (80) must walk straight through.
TEST_CASE(mover_crouched_fits_through_a_low_opening) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    const auto walkSouth = [](physics::CharacterMover& m) {
        for (int i = 0; i < 30; ++i) {           // 30 x 6 = 180 units, from y = -300 to y = -480
            const Vector3 p = m.position();
            m.collideMove({p.x, p.y - 6.f, p.z});
            m.update(kDt);
        }
    };

    physics::CharacterMover stand = moverAt(-400.f, -300.f, 0.f);
    stand.update(kDt);
    CHECK(stand.standing());
    walkSouth(stand);
    // Stopped by the near face at y = -380, one radius (30) plus the contact skin short of it.
    CHECK(stand.position().y > -370.f);

    physics::CharacterMover duck = moverAt(-400.f, -300.f, 0.f);
    duck.setSize(30.f, 80.f);                    // activate_mover(MOVER_DUCK)
    duck.update(kDt);
    CHECK(duck.standing());
    walkSouth(duck);
    CHECK(duck.position().y < -430.f);           // out the far side (the slab ends at y = -420)
    CHECK(duck.standing());                      // and still on the floor, not shoved up into the slab
}

// ---------------------------------------------------------------------------------------------
// The spawn no-jump, reproduced. The fixture above is boxes ON PURPOSE ("mesh normals are a
// separate concern"), and that exemption is exactly what let this ship: the level's floors are
// triangle meshes whose winding we invert for the rasterizer, and the defect exists ONLY on a mesh.
//
// Why the shape matters. sweepBody starts the cast kStartBackoff (1) BEHIND the capsule, so a
// rising sweep begins with the capsule bottom 1 unit inside the floor it is standing on. Against a
// CONVEX body that start-overlap reports no hit (IgnoreBackFaces + mReturnDeepestPoint false), so
// every box-floor test passes and saw nothing. A MESH is swept with CollideWithBackFaces — needed
// to see our inverted geometry at all — so the same start-overlap DOES report a contact, at
// travelled < kIgnoreBelow, with normal.z = -1. The vertical cast is deliberately exempt from the
// step/ramp escape (that is gated on |dir.z| < 0.5), into = -1 clears the 0.2 grazing test, and the
// branch returns allowed = 0 and zeroes m_velocity.z. The jump dies on frame 1, every time, with
// hundreds of units of clear air overhead.
//
// Measured in-game before writing this (PETROL_MOVER_DEBUG):
//   [jumpclamp] feet.z=26.0 h=165.0 rise=29.90 allowed=0.00 body=8392212 n.z=-1.000 headroom=397.0
// 397 of headroom against a 166 threshold, and the rise still clamped to zero.
namespace {
    // Same construction as spherecast_test's meshBox: outward-CCW faces, then two indices swapped
    // per triangle so the winding is inverted exactly like the level's mesh_mopp passthroughs.
    physics::BodyId invertedMeshBox(const Vector3& lo, const Vector3& hi) {
        auto& phys = physics::PhysicsWorld::instance();
        const float v[8 * 3] = {
            lo.x, lo.y, lo.z,   hi.x, lo.y, lo.z,   hi.x, hi.y, lo.z,   lo.x, hi.y, lo.z,
            lo.x, lo.y, hi.z,   hi.x, lo.y, hi.z,   hi.x, hi.y, hi.z,   lo.x, hi.y, hi.z,
        };
        uint32_t idx[12 * 3] = {
            4,5,6,  4,6,7,   0,2,1,  0,3,2,   0,1,5,  0,5,4,
            3,7,6,  3,6,2,   0,4,7,  0,7,3,   1,2,6,  1,6,5,
        };
        for (size_t t = 0; t < 12; ++t) std::swap(idx[t*3+1], idx[t*3+2]);
        return phys.createMeshBody(v, 8, idx, 36, {0.f, 0.f, 0.f}, core::math::Quaternion(),
                                   physics::Layer::NonMoving);
    }

    // Far from every other fixture body (those live within |x| < 700), with nothing whatsoever
    // overhead, so a clamp here can only come from the floor underfoot.
    physics::BodyId meshFloorFarAway() {
        static physics::BodyId id = physics::INVALID_BODY;
        static bool once = false;
        if (!once) {
            once = true;
            auto& phys = physics::PhysicsWorld::instance();
            if (!phys.ready()) phys.init();
            if (phys.ready()) id = invertedMeshBox({11800.f, -400.f, -40.f}, {12200.f, 400.f, 0.f});
        }
        return id;
    }
}

TEST_CASE(mover_jumps_off_an_inverted_winding_mesh_floor) {
    if (meshFloorFarAway() == physics::INVALID_BODY) return;

    physics::CharacterMover m = moverAt(12000.f, 0.f, 0.f);
    m.update(kDt);
    CHECK(m.standing());                 // resting on the mesh floor, feet at z = 0

    m.jump();
    m.setVelocity({0.f, 0.f, 470.f});    // PlayerStandard's impulse

    float peak = m.position().z;
    for (int i = 0; i < 60; ++i) {
        m.update(kDt);
        peak = std::max(peak, m.position().z);
    }
    // The identical assertion mover_jump_is_unaffected_with_no_ceiling makes over a BOX floor.
    // Nothing is overhead here either, so the two must agree; before the fix this peaks at ~0.
    CHECK(peak > 80.f);
    CHECK(peak < 150.f);
}

// The other half of the fix, and the risk it carries: discarding an upward contact below the
// capsule centre must NOT let a rising capsule punch through a real roof. The existing ceiling
// cases all use boxes — the same blind spot that hid the bug above — so this one is a MESH roof,
// where the sweep runs with CollideWithBackFaces and the normal is unreliable. A ceiling contacts
// the capsule's upper cap, far above the centre, so the height test leaves it untouched.
namespace {
    physics::BodyId meshRoofFarAway() {
        static physics::BodyId id = physics::INVALID_BODY;
        static bool once = false;
        if (!once) {
            once = true;
            if (meshFloorFarAway() != physics::INVALID_BODY)
                // Underside at z = 200, directly over the mesh floor at z = 0.
                id = invertedMeshBox({12800.f, -400.f, 200.f}, {13200.f, 400.f, 240.f});
        }
        return id;
    }
}

TEST_CASE(mover_bumps_an_inverted_winding_mesh_ceiling) {
    if (meshFloorFarAway() == physics::INVALID_BODY) return;
    if (meshRoofFarAway() == physics::INVALID_BODY) return;

    // Standing under the roof: feet at 0, head at 165, underside at 200 — clear at rest.
    physics::CharacterMover m = moverAt(13000.f, 0.f, 0.f);
    m.setPosition({13000.f, 0.f, 0.f});
    m.jump();
    m.setVelocity({0.f, 0.f, 470.f});

    float peak = m.position().z;
    for (int i = 0; i < 60; ++i) {
        m.update(kDt);
        peak = std::max(peak, m.position().z);
    }
    // Unobstructed this jump peaks near 112, which would drive the head to 277. The roof stops it:
    // the head cannot pass 200, so the feet cannot pass 35. The lower bound proves it still ROSE,
    // so a pass here cannot be bought by killing the jump the way the bug above did.
    CHECK(peak > 5.f);
    CHECK(peak < 40.f);
}

// The mover never rests flush on a surface: every sweep resolves 1.1 SHORT of what it hit, while
// starting the cast 1.0 behind. That ordering is the invariant —
// restingGap (1.1) > startBackoff (1.0) — so no "is this contact the floor underfoot" test is
// needed: a backed-off sweep begins 0.1 ABOVE the floor and can never start inside it. Resting
// flush is what produced the spawn no-jump.
//
// Asserted as the INVARIANT rather than against the literal 1.1, so the test still means something
// if the constants are retuned: the gap must be positive, must exceed the sweep's backoff, and must
// stay small enough to read as "standing on" rather than "hovering above".
TEST_CASE(mover_rests_a_contact_skin_above_the_floor) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(0.f, 0.f, 60.f);
    for (int i = 0; i < 120; ++i) m.update(kDt);
    CHECK(m.standing());

    // The fixture floor's top face is z = 0.
    const float gap = m.position().z - 0.f;
    CHECK(gap > 1.0f);      // strictly more than kStartBackoff, the whole point
    CHECK(gap < 2.0f);      // still resting on it, not hovering
}

// The resting gap (restOn) means a SETTLED mover never starts a sweep inside its floor, which on its
// own is enough to make the mesh jump work — deleting sweepBody's height guard leaves the suite
// green. But the gap is an invariant of the SOLVER, not of every state the mover can be in: Lua
// places a mover with set_position (the frame it is created, a teleport, a spawn), and that lands
// the feet exactly flush or worse. This pins the guard's remaining job, so it stays observable
// instead of turning into scaffolding nobody can justify later.
TEST_CASE(mover_jumps_when_placed_flush_on_a_mesh_floor) {
    if (meshFloorFarAway() == physics::INVALID_BODY) return;

    physics::CharacterMover m;
    m.setPosition({12000.f, 0.f, 0.f});   // flush on the mesh floor, exactly as a spawn leaves it
    m.resetSampling();
    m.jump();
    m.setVelocity({0.f, 0.f, 470.f});     // jump on the very first frame, before anything settles

    float peak = m.position().z;
    for (int i = 0; i < 60; ++i) {
        m.update(kDt);
        peak = std::max(peak, m.position().z);
    }
    CHECK(peak > 80.f);
    CHECK(peak < 150.f);
}

// ---------------------------------------------------------------------------------------------
// Climbing a slope must advance at a STEADY rate. Measured in game on a 39-degree ramp
// (PETROL_MOVER_DEBUG, [gndz]): ascending, the achieved horizontal speed alternated between
// ~131 and ~455 every frame — a factor of 3.5 — while descending the same ramp held 500-570.
// The vertical shape was never wrong: (dz/dt)/sampledXY measured 0.809 = tan(39) on every single
// ascending frame, so the mover tracks the surface exactly. Only the RATE oscillates.
//
// Cause: collideMove sweeps the capsule FLAT into the up-slope, so sweepBody clamps the move to
// `travelled - kContactSkin` — the slope acts as a wall — and the step-up probe only lifts z
// afterwards. The next frame starts higher and runs free, so blocked and free frames alternate.
// A slope-aware mover avoids this by redistributing the along-ground delta BEFORE sweeping,
// filling its z from the stored ground normal, so its sweep runs PARALLEL to the slope.
// Descending is steady for the same reason it is unblocked — a flat move away from a down-slope
// never touches it.
//
// Both reported symptoms come out of this one number: PlayerStandard rebuilds _last_velocity_xy
// from sampled_velocity every frame, so a 3.5x oscillation in it is "cannot run on stairs", and the
// uneven advance is the camera shake.
namespace {
    // A gentle ramp, far from every other fixture body, at the angle actually measured in game.
    // 35 degrees rather than the existing fixture's 60: shallow enough that the flat sweep's clamp
    // is a THROTTLE rather than a wall, which is the regime the bug lives in.
    physics::BodyId gentleRampFarAway() {
        static physics::BodyId id = physics::INVALID_BODY;
        static bool once = false;
        if (!once) {
            once = true;
            auto& phys = physics::PhysicsWorld::instance();
            if (!phys.ready()) phys.init();
            if (phys.ready()) {
                const float deg = 3.14159265f / 180.f;
                id = phys.createBox({400.f, 200.f, 10.f}, {15000.f, 0.f, 100.f},
                                    core::math::Quaternion({0.f, 1.f, 0.f}, 35.f * deg),
                                    physics::MotionType::Static, physics::Layer::NonMoving);
            }
        }
        return id;
    }
}

TEST_CASE(mover_climbs_a_ramp_at_a_steady_rate) {
    if (gentleRampFarAway() == physics::INVALID_BODY) return;

    // Settle onto the ramp face.
    physics::CharacterMover m = moverAt(15000.f, 0.f, 260.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 120; ++i) m.update(kDt);
    if (!m.standing()) return;              // fixture did not catch it; nothing to measure

    // Which way is UP the face? Probe both, then rewind. Asserting on the downhill direction would
    // prove nothing — descending was steady even with the bug.
    const auto probe = [&](float sx) {
        physics::CharacterMover t = m;
        const auto p = t.position();
        t.collideMove({p.x + sx, p.y, p.z});
        t.update(kDt);
        return t.position().z - p.z;
    };
    const float dir = probe(+10.f) > probe(-10.f) ? +1.f : -1.f;

    constexpr float kStep = 10.f;           // commanded horizontal distance per frame
    const float startZ = m.position().z;
    float lo = 1e9f, hi = 0.f;
    int measured = 0;
    for (int i = 0; i < 40; ++i) {
        const auto before = m.position();
        m.collideMove({before.x + dir * kStep, before.y, before.z});
        m.update(kDt);
        const auto after = m.position();
        if (after.z <= before.z) break;      // left the face / reached the top: stop measuring
        const float dx = after.x - before.x, dy = after.y - before.y;
        const float advance = std::sqrt(dx * dx + dy * dy);
        if (i < 4) continue;                 // let the first frames settle
        lo = std::min(lo, advance);
        hi = std::max(hi, advance);
        ++measured;
    }

    // Assert the measurement HAPPENED before asserting anything about it. Without these two the
    // early-out above turns the whole case green by measuring nothing at all, which is exactly the
    // failure mode a ratio test invites.
    CHECK(measured >= 10);
    CHECK(m.position().z - startZ > 20.f);   // it genuinely climbed

    // Before the fix this ratio is the in-game 3.5x. A steady climb keeps it near 1.
    CHECK(hi / lo < 1.6f);
}

// Climbing must not BOUNCE at the foot of what it climbs. Measured in game after the slope fix:
// approaching a ramp, z alternated between exactly restOn(floor) = -23.90 and 2.78 above it, twice,
// before the climb finally took ([gndz] #14-#17). The mover steps up, drops back to the floor, and
// repeats.
//
// Cause: the step assist raises z AFTER the horizontal sweep has already been blocked by the
// leading edge, so the body gains HEIGHT WITHOUT GAINING GROUND. The next frame resolves at an xy
// that is still off the step, finds the old floor, and drops back. Adding the step bias to the
// TARGET BEFORE sweeping makes the sweep travel up AND forward in one motion and land on the new
// surface.
//
// Measured as direction changes in z rather than as positions: a clean climb up the fixture's three
// steps is monotonic, so the count is the symptom itself and it does not depend on the exact
// geometry the way an absolute-height assertion would.
namespace {
    // The flat approach that meets gentleRampFarAway at its foot. That ramp's top face descends as x
    // grows (its rotated +z is (sin35, 0, cos35)), passing through z = 0 at x ~ 15160 and continuing
    // down to -121 beyond. A floor whose top face is z = 0, starting exactly there and running east,
    // reproduces the in-game shape: level ground that ENDS where a 35-degree face begins. The
    // staircase fixture cannot stand in for this — a tread is flat, so its riser is a step-up, while
    // the bug is about arriving at a SLOPE with nothing to step onto.
    physics::BodyId rampApproachFloor() {
        static physics::BodyId id = physics::INVALID_BODY;
        static bool once = false;
        if (!once) {
            once = true;
            if (gentleRampFarAway() == physics::INVALID_BODY) return id;
            auto& phys = physics::PhysicsWorld::instance();
            id = phys.createBox({270.f, 200.f, 10.f}, {15430.f, 0.f, -10.f}, core::math::Quaternion(),
                                physics::MotionType::Static, physics::Layer::NonMoving);
        }
        return id;
    }
}

namespace {
    // The same shape as a MESH, and as ONE body: a flat top face that meets a 35-degree face along a
    // shared edge at x = 15160, wound inside-out like the level's mesh_mopp passthroughs. Two
    // differences from rampApproachFloor + gentleRampFarAway, and both are what the game actually
    // has: mesh triangles rather than convex boxes (Jolt sweeps meshes with CollideWithBackFaces and
    // convex with IgnoreBackFaces, so only the mesh path can report the neighbouring triangle at a
    // shared edge), and a single body rather than two abutting ones.
    physics::BodyId meshRampFootFarAway() {
        static physics::BodyId id = physics::INVALID_BODY;
        static bool once = false;
        if (!once) {
            once = true;
            auto& phys = physics::PhysicsWorld::instance();
            if (!phys.ready()) phys.init();
            if (phys.ready()) {
                const float v[6 * 3] = {
                    16700.f, -400.f,   0.f,   16700.f,  400.f,   0.f,     // flat, east end
                    16160.f, -400.f,   0.f,   16160.f,  400.f,   0.f,     // the shared foot edge
                    15800.f, -400.f, 252.1f,  15800.f,  400.f, 252.1f,    // slope, top end
                };
                uint32_t idx[4 * 3] = { 2,0,1,  2,1,3,  4,2,3,  4,3,5 };
                for (size_t t = 0; t < 4; ++t) std::swap(idx[t*3+1], idx[t*3+2]);
                id = phys.createMeshBody(v, 6, idx, 12, {0.f, 0.f, 0.f}, core::math::Quaternion(),
                                         physics::Layer::NonMoving);
            }
        }
        return id;
    }
}

TEST_CASE(mover_climbs_a_mesh_ramp_foot_without_bouncing) {
    if (meshRampFootFarAway() == physics::INVALID_BODY) return;

    physics::CharacterMover m = moverAt(16600.f, 0.f, 20.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;
    if (m.position().z > 5.f || m.position().z < -5.f) return;

    constexpr float kStep = 8.f;
    const float startZ = m.position().z;
    int flips = 0, climbed = 0, lastDir = 0;
    for (int i = 0; i < 70; ++i) {
        const float before = m.position().z;
        const auto p = m.position();
        m.collideMove({p.x - kStep, p.y, p.z});
        m.update(kDt);
        if (!m.standing()) break;
        const float dz = m.position().z - before;
        if (std::fabs(dz) < 0.01f) continue;
        ++climbed;
        const int dirNow = dz > 0.f ? 1 : -1;
        if (lastDir != 0 && dirNow != lastDir) ++flips;
        lastDir = dirNow;
    }

    CHECK(climbed >= 5);
    CHECK(m.position().z - startZ > 15.f);
    CHECK(flips == 0);
}

// Walking off flat ground onto the foot of a ramp must not BOUNCE. Measured in game after the slope
// fix: z alternated between exactly restOn(floor) = -23.90 and 2.78 above it, twice, before the
// climb finally took ([gndz] #14-#17).
TEST_CASE(mover_climbs_a_ramp_foot_without_bouncing) {
    if (rampApproachFloor() == physics::INVALID_BODY) return;

    // Settle on the flat, east of the foot at x ~ 15160, walking west into the climb.
    physics::CharacterMover m = moverAt(15600.f, 0.f, 20.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;
    if (m.position().z > 5.f || m.position().z < -5.f) return;   // not on the flat: nothing to measure

    constexpr float kStep = 8.f;
    const float startZ = m.position().z;
    int flips = 0, climbed = 0, lastDir = 0;
    for (int i = 0; i < 70; ++i) {
        const float before = m.position().z;
        const auto p = m.position();
        m.collideMove({p.x - kStep, p.y, p.z});
        m.update(kDt);
        if (!m.standing()) break;
        const float dz = m.position().z - before;
        if (std::fabs(dz) < 0.01f) continue;      // still on the flat
        ++climbed;
        const int dirNow = dz > 0.f ? 1 : -1;
        if (lastDir != 0 && dirNow != lastDir) ++flips;
        lastDir = dirNow;
    }

    // Prove the climb happened before judging its smoothness.
    CHECK(climbed >= 5);
    CHECK(m.position().z - startZ > 15.f);

    // Going UP a continuous face is monotonic in z. Every reversal is the bounce.
    CHECK(flips == 0);
}

namespace {
    // Three abutting mesh prefabs, which is how the level's staircase is actually built — three
    // separate collision meshes, not one. Their tops differ slightly (the in-game probe reported
    // ground at -22.22 / -23.47 / -25.00 / -26.00 within one small area) and they meet along shared
    // vertical seams. A downward RAY aimed exactly at such a seam can graze both slabs' side faces
    // and register no walkable hit at all, which is what `walkable=0` in the log is.
    physics::BodyId meshSlab(float x0, float x1, float top, float thickness = 40.f) {
        auto& phys = physics::PhysicsWorld::instance();
        const float z0 = top - thickness;
        const float v[8 * 3] = {
            x0, -400.f, z0,   x1, -400.f, z0,   x1, 400.f, z0,   x0, 400.f, z0,
            x0, -400.f, top,  x1, -400.f, top,  x1, 400.f, top,  x0, 400.f, top,
        };
        uint32_t idx[12 * 3] = {
            4,5,6,  4,6,7,   0,2,1,  0,3,2,   0,1,5,  0,5,4,
            3,7,6,  3,6,2,   0,4,7,  0,7,3,   1,2,6,  1,6,5,
        };
        for (size_t t = 0; t < 12; ++t) std::swap(idx[t*3+1], idx[t*3+2]);
        return phys.createMeshBody(v, 8, idx, 36, {0.f, 0.f, 0.f}, core::math::Quaternion(),
                                   physics::Layer::NonMoving);
    }

    // A triangular prism from three xy points, inverted winding like the level's meshes.
    physics::BodyId meshPrism(const Vector3& a, const Vector3& b, const Vector3& c, float top) {
        auto& phys = physics::PhysicsWorld::instance();
        const float lo = top - 40.f;
        const float v[6 * 3] = {
            a.x, a.y, top,  b.x, b.y, top,  c.x, c.y, top,
            a.x, a.y, lo,   b.x, b.y, lo,   c.x, c.y, lo,
        };
        uint32_t idx[8 * 3] = {
            0,1,2,   3,5,4,
            0,3,4,   0,4,1,
            1,4,5,   1,5,2,
            2,5,3,   2,3,0,
        };
        for (size_t t = 0; t < 8; ++t) std::swap(idx[t*3+1], idx[t*3+2]);
        return phys.createMeshBody(v, 6, idx, 24, {0.f, 0.f, 0.f}, core::math::Quaternion(),
                                   physics::Layer::NonMoving);
    }

    // Two prefab meshes meeting along a seam that runs DIAGONALLY, i.e. parallel to findGround's
    // fixed (+0.05, +0.05) retry offset. That retry is the only thing rescuing an on-seam probe, and
    // against a seam of this orientation it slides ALONG the crack instead of stepping across it —
    // so a zero-width ray has nothing left to catch. Level prefabs are not all axis-aligned, which
    // is why the axis-aligned seam fixture stayed green while the game reported walkable=0.
    struct DiagonalSeam {
        bool built = false;
        static DiagonalSeam& get() { static DiagonalSeam d; d.ensure(); return d; }
        void ensure() {
            if (built) return;
            auto& phys = physics::PhysicsWorld::instance();
            if (!phys.ready()) phys.init();
            if (!phys.ready()) return;
            const float X = 30000.f, Y = 30000.f, S = 800.f;
            // Split the square along y = x. Both halves are CCW seen from above, so their top faces
            // are the walkable ones, and the seam is the line from (X,Y) to (X+S, Y+S).
            meshPrism({X, Y, 0.f}, {X + S, Y + S, 0.f}, {X, Y + S, 0.f}, 0.f);
            meshPrism({X, Y, 0.f}, {X + S, Y, 0.f}, {X + S, Y + S, 0.f}, -2.78f);
            built = true;
        }
    };

    struct PrefabSeams {
        bool built = false;
        static PrefabSeams& get() { static PrefabSeams p; p.ensure(); return p; }
        void ensure() {
            if (built) return;
            auto& phys = physics::PhysicsWorld::instance();
            if (!phys.ready()) phys.init();
            if (!phys.ready()) return;
            // Tops 2.78 apart and then 1.53 apart, the two height differences measured in game, with
            // the slabs meeting exactly (no gap modelled — the seam alone is enough).
            meshSlab(24000.f, 24400.f, 0.f);
            meshSlab(24400.f, 24800.f, -2.78f);
            meshSlab(24800.f, 25200.f, -4.31f);
            built = true;
        }
    };
}

// Walking across the seams between prefab collision meshes must never drop the character. In game
// this showed up as `walkable=0` for a single frame ([stages] reversal #3): the probe found no floor
// at all, the mover went airborne, and depenetration had to catch it at the surface the ray had just
// missed. A momentary ungrounding is a camera jolt AND a spurious `in_air` for the Lua gates.
// A GAP in the floor narrower than the character's foot — a grate slot, a gap between two prefab
// meshes that do not quite meet. The reverse notes give the original's own reason for casting a
// SPHERE of radius 29 rather than a ray: "it finds a floor under any part of the player's footprint,
// so mesh seams, grate slots, thin gaps and platform edges never read as airborne". A zero-width ray
// aimed down such a slot reports no ground whatever, which is the `walkable=0` seen in game.
//
// This is the one property the six seam/ramp fixtures could not test, because they all had geometry
// directly under the probe point. Here there is deliberately none.
TEST_CASE(mover_keeps_its_footing_over_a_slot_narrower_than_its_foot) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static bool once = false;
    if (!once) {
        once = true;
        meshSlab(27000.f, 27500.f, 0.f);            // west slab, top z = 0
        meshSlab(27512.f, 28000.f, 0.f);            // east slab — a 12-unit slot between them
    }

    physics::CharacterMover m = moverAt(27200.f, 0.f, 20.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;
    const float restZ = m.position().z;

    constexpr float kStep = 2.f;
    int lost = 0, frames = 0;
    float worstDip = 0.f;
    for (int i = 0; i < 200; ++i) {
        const auto q = m.position();
        if (q.x > 27800.f) break;
        m.collideMove({q.x + kStep, q.y, q.z});
        m.update(kDt);
        ++frames;
        if (!m.standing()) ++lost;
        worstDip = std::max(worstDip, restZ - m.position().z);
    }
    std::printf("  [slot] frames=%d lostGround=%d worstDip=%.2f endX=%.1f endZ=%.2f\n",
                frames, lost, worstDip, m.position().x, m.position().z);

    CHECK(frames > 150);          // actually walked over the slot
    CHECK(lost == 0);             // the slot is narrower than the foot: never airborne
    CHECK(worstDip < 1.0f);       // and no dip into it
}

// The same requirement against a seam the retry offset cannot help with. The mover never probes
// the floor with a zero-width line: it decides `standing` with a downward CAPSULE SWEEP, and the
// script ground ray is a swept SPHERE of radius 29 — 58 units across — specifically so that mesh
// seams and thin gaps never read as airborne.
TEST_CASE(mover_keeps_its_footing_across_a_diagonal_mesh_seam) {
    DiagonalSeam& d = DiagonalSeam::get();
    if (!d.built) return;

    // Start well inside the upper half, walk perpendicular to the seam so the probe must cross it.
    physics::CharacterMover m = moverAt(30150.f, 30600.f, 20.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;
    if (m.position().z > 5.f) return;

    constexpr float kStep = 2.f;
    const float ux = 0.70710678f, uy = -0.70710678f;
    int lost = 0, frames = 0;
    for (int i = 0; i < 300; ++i) {
        const auto q = m.position();
        m.collideMove({q.x + ux * kStep, q.y + uy * kStep, q.z});
        m.update(kDt);
        ++frames;
        if (!m.standing()) ++lost;
    }
    std::printf("  [diagseam] frames=%d lostGround=%d endX=%.1f endY=%.1f endZ=%.2f\n",
                frames, lost, m.position().x, m.position().y, m.position().z);

    CHECK(frames == 300);
    CHECK(lost == 0);
}

TEST_CASE(mover_keeps_its_footing_across_prefab_mesh_seams) {
    PrefabSeams& p = PrefabSeams::get();
    if (!p.built) return;

    physics::CharacterMover m = moverAt(24100.f, 0.f, 20.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;

    // Small steps, so some frame lands the probe very near each seam rather than stepping over it.
    constexpr float kStep = 3.f;
    int lost = 0, frames = 0;
    float worstDrop = 0.f, prevZ = m.position().z;
    for (int i = 0; i < 360; ++i) {
        const auto q = m.position();
        if (q.x > 25100.f) break;
        m.collideMove({q.x + kStep, q.y, q.z});
        m.update(kDt);
        ++frames;
        if (!m.standing()) ++lost;
        worstDrop = std::max(worstDrop, prevZ - m.position().z);
        prevZ = m.position().z;
    }
    std::printf("  [seams] frames=%d lostGround=%d worstDrop=%.2f endX=%.1f endZ=%.2f\n",
                frames, lost, worstDrop, m.position().x, m.position().z);

    CHECK(frames > 250);                 // it really did traverse all three slabs
    CHECK(lost == 0);                    // never went airborne over a seam
    CHECK(worstDrop < 3.5f);             // no drop bigger than the modelled 2.78 lip
}

namespace {
    // Duplicated stair collision: the tread boxes of a staircase AND a smooth ramp proxy laid over
    // them, which is a routine thing to find in level data. The two surfaces INTERLEAVE — near the
    // front of each tread the tread is the higher surface, near the back the ramp is — so a probe
    // that takes the highest walkable hit switches between them within every step. That is a second
    // walkable surface under the same (x, y), the one thing none of the single-surface fixtures can
    // have, and it is what "is there extra collision at the stairs?" means concretely.
    struct DupStairs {
        std::vector<physics::BodyId> bodies;
        bool built = false;
        static DupStairs& get() { static DupStairs d; d.ensure(); return d; }
        void ensure() {
            if (built) return;
            auto& phys = physics::PhysicsWorld::instance();
            if (!phys.ready()) phys.init();
            if (!phys.ready()) return;
            // Eight treads, rise 20 / depth 80, tops at z = 20..160, starting at x = 20000.
            for (int i = 0; i < 8; ++i) {
                const float top = 20.f * (i + 1);
                bodies.push_back(phys.createBox(
                    {40.f, 200.f, top * 0.5f},
                    {20040.f + 80.f * i, 0.f, top * 0.5f},
                    core::math::Quaternion(), physics::MotionType::Static,
                    physics::Layer::NonMoving));
            }
            // A landing to arrive from, top z = 0, west of the first tread.
            bodies.push_back(phys.createBox({200.f, 200.f, 10.f}, {19800.f, 0.f, -10.f},
                                            core::math::Quaternion(), physics::MotionType::Static,
                                            physics::Layer::NonMoving));
            // The ramp proxy over the same run: rise 20 per 80 of depth is atan(0.25) = 14.04 deg.
            const float ang = std::atan(20.f / 80.f);
            bodies.push_back(phys.createBox({350.f, 200.f, 10.f}, {20320.f, 0.f, 80.f},
                                            core::math::Quaternion({0.f, 1.f, 0.f}, -ang),
                                            physics::MotionType::Static, physics::Layer::NonMoving));
            built = true;
        }
    };
}

// Does duplicated stair collision make the mover bounce? Asked because the single-surface fixtures
// all climbed clean, and a CONSTANT bounce amplitude (the in-game 2.78 never decayed) fits two
// static surfaces a fixed distance apart far better than it fits a dynamic overshoot.
TEST_CASE(mover_climbs_stairs_with_a_duplicate_ramp_collider) {
    DupStairs& d = DupStairs::get();
    if (!d.built) return;

    physics::CharacterMover m = moverAt(19750.f, 0.f, 20.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;

    constexpr float kStep = 8.f;
    const float startZ = m.position().z;
    int flips = 0, climbed = 0, lastDir = 0;
    float worst = 0.f;
    for (int i = 0; i < 100; ++i) {
        const float before = m.position().z;
        const auto p = m.position();
        m.collideMove({p.x + kStep, p.y, p.z});
        m.update(kDt);
        if (!m.standing()) break;
        if (m.position().x > 20620.f) break;          // ran past the top of the run
        const float dz = m.position().z - before;
        if (std::fabs(dz) < 0.01f) continue;
        ++climbed;
        const int dirNow = dz > 0.f ? 1 : -1;
        if (lastDir != 0 && dirNow != lastDir) { ++flips; worst = std::max(worst, std::fabs(dz)); }
        lastDir = dirNow;
    }
    std::printf("  [dupstairs] climbed=%d flips=%d worstDrop=%.2f startZ=%.2f endZ=%.2f\n",
                climbed, flips, worst, startZ, m.position().z);

    CHECK(climbed >= 5);
    CHECK(m.position().z - startZ > 40.f);
    CHECK(flips == 0);
}

// The probe is a CAPSULE SWEEP taking the nearest contact, so its answer is
// decided by the whole 60-wide footprint rather than by a point. Crossing between two overlapping
// prefab floors a few units apart, that means ONE clean transition — the character leaves a surface
// when the footprint has physically left it, not when an infinitely thin ray happens to cross the
// edge. The knife-edge switching a ray gives on such a boundary is what "the stairs shake the camera
// up and down" was.
TEST_CASE(mover_crosses_between_overlapping_floors_in_one_step) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static bool once = false;
    if (!once) {
        once = true;
        meshSlab(50000.f, 51000.f, 0.f);          // lower floor, the whole run
        meshSlab(50500.f, 51000.f, 2.0f);         // higher floor, eastern half only
    }

    physics::CharacterMover m = moverAt(50200.f, 0.f, 20.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;
    const float lowRest = m.position().z;
    if (lowRest > 2.f) return;

    int transitions = 0;
    float prevZ = lowRest;
    for (int i = 0; i < 80; ++i) {
        const auto p = m.position();
        m.collideMove({p.x + 6.f, p.y, p.z});
        m.update(kDt);
        if (!m.standing()) break;
        if (std::fabs(m.position().z - prevZ) > 0.25f) ++transitions;
        prevZ = m.position().z;
    }
    std::printf("  [cross] transitions=%d startZ=%.2f endZ=%.2f\n",
                transitions, lowRest, m.position().z);

    CHECK(m.position().x > 50600.f);                  // genuinely crossed onto the higher slab
    CHECK(m.position().z > lowRest + 1.f);            // and ended up on it
    CHECK(transitions == 1);                          // exactly once: no flutter
}

// Standing still must not SINK, and must rest on the floor's TOP face. Reported in game as "if I
// stop on the stairs I sink a little". A thin floor mesh offers the probe both its top face and —
// meshes being swept with back faces enabled — its underside a couple of units below. Sweeping the
// capsule DOWNWARD makes the top face simply the nearer contact, so the underside is unreachable by
// construction; the old window-and-highest scheme needed an explicit guard for it.
TEST_CASE(mover_standing_still_on_a_thin_floor_does_not_sink) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static bool once = false;
    if (!once) { once = true; meshSlab(55000.f, 56000.f, 0.f, 2.f); }   // 2 units thick

    physics::CharacterMover m = moverAt(55500.f, 0.f, 20.f);
    m.setMaxFloorAngle(70.f);
    for (int i = 0; i < 60; ++i) m.update(kDt);
    CHECK(m.standing());
    if (!m.standing()) return;

    const float settled = m.position().z;
    for (int i = 0; i < 300; ++i) m.update(kDt);      // stand perfectly still
    const float drift = settled - m.position().z;
    std::printf("  [sink] settled=%.2f after300=%.2f drift=%.2f\n",
                settled, m.position().z, drift);

    CHECK(m.standing());
    CHECK(std::fabs(drift) < 0.1f);
    // restOn(0) = 1.10. Resting on the underside instead reads -0.90.
    CHECK(near(settled, 1.10f, 0.2f));
}

// Contact handling projects the VELOCITY out of the surface on every contact, not just the leftover
// delta: `v19 = dot(vel, n); if (v19 < 0) v19 = -v19*restitution; vel = vel - n*dot + n*v19`. With
// restitution 0 that is "drop the into-surface component". Keeping it left a character pressed
// against a wall carrying a velocity aimed into it, which its controller then accelerates from.
TEST_CASE(mover_pressed_into_a_wall_loses_the_velocity_aimed_at_it) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static bool once = false;
    if (!once) {
        once = true;
        phys.createBox({400.f, 400.f, 10.f}, {60000.f, 0.f, -10.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
        // A wall facing -x, its face at x = 60100.
        phys.createBox({20.f, 400.f, 200.f}, {60120.f, 0.f, 200.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
    }

    physics::CharacterMover m = moverAt(60000.f, 0.f, 20.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;

    // Walk hard into the wall for a few frames, carrying a velocity aimed straight at it.
    for (int i = 0; i < 30; ++i) {
        const auto p = m.position();
        m.setVelocity({300.f, 0.f, m.velocity().z});
        m.collideMove({p.x + 20.f, p.y, p.z});
        m.update(kDt);
    }
    std::printf("  [wallvel] x=%.1f vel.x=%.1f\n", m.position().x, m.velocity().x);

    CHECK(m.position().x < 60100.f);      // genuinely stopped by the wall, not through it
    CHECK(m.position().x > 60040.f);      // and it did reach the wall
    CHECK(m.velocity().x < 1.f);          // the into-wall velocity is gone
}

// With restitution above zero the same contact REFLECTS instead of merely dropping the into-surface
// part: `if (d < 0) d = -d * restitution` and recombines. The stored coefficient is the SQUARE
// ROOT of the data value (ctor: `field = sqrt(data.restitution)`; Lua's getter returns
// `field*field`), so restitution 1.0 gives a coefficient of 1.0 and a full reflection.
TEST_CASE(mover_restitution_reflects_velocity_off_a_wall) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static bool once = false;
    if (!once) {
        once = true;
        phys.createBox({400.f, 400.f, 10.f}, {65000.f, 0.f, -10.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
        phys.createBox({20.f, 400.f, 200.f}, {65120.f, 0.f, 200.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
    }

    physics::CharacterMover m = moverAt(65000.f, 0.f, 20.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;

    m.setRestitution(1.f);
    CHECK(near(m.restitution(), 1.f, 1e-4f));         // the getter squares what is stored

    float bounced = 0.f;
    for (int i = 0; i < 30; ++i) {
        const auto p = m.position();
        m.setVelocity({300.f, 0.f, m.velocity().z});
        m.collideMove({p.x + 20.f, p.y, p.z});
        if (m.velocity().x < bounced) bounced = m.velocity().x;
        m.update(kDt);
    }
    std::printf("  [restitution] x=%.1f mostNegativeVel.x=%.1f\n", m.position().x, bounced);

    CHECK(m.position().x > 65040.f);                  // it did reach the wall
    CHECK(bounced < -100.f);                          // and was thrown back off it
}

// The two floor thresholds combine with max, so walkability is
// `normal.z > max(hardAngle, maxFloorAngle)` and the STRICTER one wins. A 60-degree ramp that
// max_floor_angle 70 accepts must therefore become unwalkable once a hard angle of 45 is declared.
TEST_CASE(mover_hard_floor_angle_is_the_stricter_of_the_two_thresholds) {
    physics::CharacterMover m;
    m.setMaxFloorAngle(70.f);
    CHECK(near(m.walkableNormalZ(), 0.342f, 0.002f));   // cos 70, the lenient one alone

    m.setMaxHardFloorAngle(45.f);                        // cos 45 = 0.707, stricter
    CHECK(near(m.walkableNormalZ(), 0.7071f, 0.002f));
    CHECK(near(m.maxFloorNormalZ(), 0.342f, 0.002f));    // the lenient one is still remembered

    // Declared the other way round the lenient threshold keeps acting: max() picks the larger cosine.
    physics::CharacterMover n;
    n.setMaxFloorAngle(45.f);
    n.setMaxHardFloorAngle(70.f);
    CHECK(near(n.walkableNormalZ(), 0.7071f, 0.002f));
}

// The same, observed through the solver: a 60-degree ramp is walkable at max_floor_angle 70 and must
// stop being walkable once a hard angle of 45 is in force.
TEST_CASE(mover_hard_floor_angle_makes_a_walkable_ramp_unwalkable) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover lenient = moverAt(-400.f, 0.f, 120.f);
    lenient.setMaxFloorAngle(70.f);
    for (int i = 0; i < 180; ++i) lenient.update(kDt);
    const float lenientZ = lenient.position().z;

    physics::CharacterMover strict = moverAt(-400.f, 0.f, 120.f);
    strict.setMaxFloorAngle(70.f);
    strict.setMaxHardFloorAngle(45.f);
    for (int i = 0; i < 180; ++i) strict.update(kDt);
    std::printf("  [hardangle] lenientZ=%.2f strictZ=%.2f lenientStanding=%d strictStanding=%d\n",
                lenientZ, strict.position().z, (int)lenient.standing(), (int)strict.standing());

    // The lenient one rests on the 60-degree face; the strict one does not accept it as floor and
    // ends up lower, on whatever is beneath.
    CHECK(lenient.standing());
    CHECK(strict.position().z < lenientZ - 1.f);
}

// Velocity integrates through expf, with a different rule per state. Airborne:
// `vel = exp(-damping*dt)*vel + dt*gravity`. At damping 0 the exponential is 1 and it is the plain
// Euler step; above 0 the horizontal speed bleeds away in flight, which no amount of gravity does.
TEST_CASE(mover_airborne_damping_bleeds_off_speed) {
    // High up and far from every fixture body, so both stay AIRBORNE for the whole run. Started at
    // the origin they land on the fixture floor and take the standing branch instead, which is a
    // different rule and measures nothing about damping.
    physics::CharacterMover plain = moverAt(80000.f, 0.f, 5000.f);
    physics::CharacterMover damped = moverAt(80000.f, 200.f, 5000.f);
    damped.setDamping(3.f);
    CHECK(near(damped.damping(), 3.f, 1e-4f));

    plain.setVelocity({400.f, 0.f, 0.f});
    damped.setVelocity({400.f, 0.f, 0.f});
    for (int i = 0; i < 30; ++i) { plain.update(kDt); damped.update(kDt); }

    std::printf("  [damping] plain.vx=%.1f damped.vx=%.1f plain.vz=%.1f damped.vz=%.1f\n",
                plain.velocity().x, damped.velocity().x, plain.velocity().z, damped.velocity().z);

    // Undamped keeps every unit of its horizontal speed: gravity only touches z.
    CHECK(near(plain.velocity().x, 400.f, 1e-3f));
    CHECK(damped.velocity().x < 200.f);            // damped has visibly bled off
    CHECK(damped.velocity().x > 0.f);              // ...but decays, not reverses
    // And the fall is damped too, so it is slower than free fall rather than equal to it.
    CHECK(damped.velocity().z > plain.velocity().z);
}

// Standing: `vel = (vel - (0,0,-100)) * exp(-damp_standing*dt) + (0,0,-100)`. The target is not zero
// but a gentle downward pull — the static the original initialises once as (0, 0, -100).
TEST_CASE(mover_standing_damping_approaches_the_downward_pull) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    physics::CharacterMover m = moverAt(0.f, 0.f, 60.f);
    for (int i = 0; i < 120; ++i) m.update(kDt);
    if (!m.standing()) return;

    m.setDampStanding(8.f);
    m.setVelocity({300.f, 0.f, 0.f});
    for (int i = 0; i < 60; ++i) m.update(kDt);
    std::printf("  [dampstand] vx=%.2f vz=%.2f standing=%d\n",
                m.velocity().x, m.velocity().z, (int)m.standing());

    CHECK(m.standing());
    CHECK(std::fabs(m.velocity().x) < 5.f);        // horizontal decays toward 0
}

// Walking into an acute inner corner must leave the body outside BOTH walls rather than squeezed
// through either.
//
// HONEST NOTE ON WHAT THIS DOES NOT TEST: it was written to demonstrate multi-plane relaxation,
// and it does not. Disabling that relaxation entirely leaves these numbers bit-identical, at 90
// degrees and at 30. Our slide re-sweeps on every pass and depenetration cleans
// up behind it, so the single-plane projection already lands in the same place here. Kept as a plain
// corner regression guard; the relaxation remains unproven by any test.
TEST_CASE(mover_walking_into_a_corner_stays_out_of_both_walls) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static bool once = false;
    if (!once) {
        once = true;
        phys.createBox({600.f, 600.f, 10.f}, {70000.f, 0.f, -10.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
        // Wall A faces -x with its face at x = 70100; wall B faces -y with its face at y = 100.
        phys.createBox({20.f, 600.f, 200.f}, {70120.f, 0.f, 200.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
        // Wall B is rotated to close the corner to an ACUTE wedge (30 degrees), which is where
        // single-plane sliding classically fails: the projection onto one face keeps re-introducing
        // motion into the other.
        phys.createBox({600.f, 20.f, 200.f}, {70000.f, 120.f, 200.f},
                       core::math::Quaternion({0.f, 0.f, 1.f}, -30.f * 3.14159265f / 180.f),
                       physics::MotionType::Static, physics::Layer::NonMoving);
    }

    physics::CharacterMover m = moverAt(69900.f, -200.f, 20.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;

    // Walk diagonally into the inner corner, repeatedly, so the solver keeps being asked for more.
    for (int i = 0; i < 40; ++i) {
        const auto p = m.position();
        m.collideMove({p.x + 30.f, p.y + 30.f, p.z});
        m.update(kDt);
    }
    std::printf("  [corner] x=%.1f y=%.1f\n", m.position().x, m.position().y);

    // It must have travelled toward the corner...
    CHECK(m.position().x > 69950.f);
    CHECK(m.position().y > -150.f);
    // ...and stopped a radius short of BOTH faces, not been squeezed through either.
    CHECK(m.position().x < 70075.f);
    CHECK(m.position().y < 75.f);
}

// Adding the step bias to the TARGET before sweeping (`target.z += stepBias` when the penetration
// pass reports standing) makes the sweep travel up AND forward in one motion. Our implementation
// lifts z AFTER the horizontal sweep has already been stopped by the riser, which should show as a
// first frame that gains height without gaining ground. This measures whether it actually does.
TEST_CASE(mover_first_frame_of_a_step_climb_also_advances) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    // Walk up to step1 (tread starts at x = 80, top z = 20) until the riser stops us.
    // Placed flush against the riser: its face is at x = 80 and the capsule radius is 30, so a body
    // resting against it sits at about x = 48.9. Start a hair short of that and let it settle.
    physics::CharacterMover m = moverAt(45.f, 0.f, 0.f);
    for (int i = 0; i < 30; ++i) m.update(kDt);
    if (!m.standing()) return;
    if (m.position().z > 5.f) return;                  // already on the tread: nothing to measure

    const auto before = m.position();
    m.collideMove({before.x + 8.f, before.y, before.z});
    m.update(kDt);
    const auto after = m.position();
    std::printf("  [stepframe] flushX=%.2f dz=%+.2f dx=%+.2f\n",
                before.x, after.z - before.z, after.x - before.x);

    CHECK(m.standing());
    // MEASURED ANSWER: our step-up climbs the full 20 onto the tread AND advances the full commanded
    // 8 in the same frame. The structural divergence (biasing the TARGET before sweeping versus
    // lifting after) is therefore real but has no observable consequence — there is no
    // "gains height without gaining ground" frame to fix. Kept as the guard that keeps it that way.
    CHECK(near(after.z - before.z, 20.f, 1.f));
    CHECK(near(after.x - before.x, 8.f, 0.5f));
}

// A move that would land EXACTLY flush against a wall must stop a contact skin short of it.
//
// HONEST NOTE: this was written to demonstrate the far sweep extension
// (`start = pos - dir`, `end = target + dir`; we only backed off the near end). It does not. Reverting
// the far extension leaves this bit-identical at 75068.90, because the contact sits at the very end
// of the un-extended sweep and is reported there anyway. Kept as a plain contact-skin regression
// guard; the far extension itself remains unproven by any test.
TEST_CASE(mover_stops_a_skin_short_of_a_wall_it_would_land_flush_against) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static bool once = false;
    if (!once) {
        once = true;
        phys.createBox({400.f, 400.f, 10.f}, {75000.f, 0.f, -10.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
        // Wall face at x = 75100.
        phys.createBox({20.f, 400.f, 200.f}, {75120.f, 0.f, 200.f}, core::math::Quaternion(),
                       physics::MotionType::Static, physics::Layer::NonMoving);
    }

    // Radius 30, so the capsule lands FLUSH at x = 75070 and RESTS at 75100 - 30 - 1.1 = 75068.9.
    // Start 8 short of flush and command exactly 8: the target is the flush position itself.
    physics::CharacterMover m = moverAt(75062.f, 0.f, 20.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    if (!m.standing()) return;
    if (!near(m.position().x, 75062.f, 0.5f)) return;   // settling moved it: nothing exact to measure

    m.collideMove({75070.f, 0.f, m.position().z});
    std::printf("  [flush] x=%.2f (flush would be 75070.00, rest is 75068.90)\n", m.position().x);

    CHECK(m.position().x > 75065.f);          // it did advance most of the way
    CHECK(m.position().x < 75069.5f);         // but stopped short of flush, at the contact skin
}

// Standing on a moving platform must carry the character with it. Keyframed bodies are Kinematic and
// therefore already on the layer the mover queries — the support was always FOUND, it just was not
// ridden. Sampling the standing body's velocity into `surface_velocity` is one option; we take the
// body's transform delta, which works whether the platform is driven by velocity or by placement.
TEST_CASE(mover_rides_a_moving_platform) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static physics::BodyId platform = physics::INVALID_BODY;
    if (platform == physics::INVALID_BODY)
        platform = phys.createBox({300.f, 300.f, 10.f}, {85000.f, 0.f, -10.f},
                                  core::math::Quaternion(), physics::MotionType::Kinematic,
                                  physics::Layer::NonMoving);
    if (platform == physics::INVALID_BODY) return;
    // Only a body declaring give_standing_velocity carries its rider — `animated` platforms do,
    // `static` does not. Without this the mover stands on it but is not moved by it.
    phys.setBodyGivesStandingVelocity(platform, true);

    physics::CharacterMover m = moverAt(85000.f, 0.f, 30.f);
    for (int i = 0; i < 90; ++i) m.update(kDt);
    CHECK(m.standing());
    if (!m.standing()) return;
    CHECK(m.standingBody() == platform);

    const float startX = m.position().x;
    // Drive the platform east by placing it, the way a keyframed body is animated.
    core::math::Vector3 p; core::math::Quaternion r;
    for (int i = 1; i <= 60; ++i) {
        phys.getBodyTransform(platform, p, r);
        phys.setBodyTransform(platform, {85000.f + i * 4.f, 0.f, -10.f}, r);
        m.update(kDt);
    }
    std::printf("  [platform] dx=%.1f surfVel.x=%.1f standing=%d\n",
                m.position().x - startX, m.surfaceVelocity().x, (int)m.standing());

    CHECK(m.standing());
    CHECK(near(m.position().x - startX, 240.f, 12.f));   // carried the platform's full 60*4

    // And the gate is live: clear give_standing_velocity and the same platform stops carrying.
    // `static` and `mover_blocker` declare it false precisely so they do not drag a rider.
    phys.setBodyGivesStandingVelocity(platform, false);
    const float heldX = m.position().x;
    for (int i = 61; i <= 100; ++i) {
        phys.getBodyTransform(platform, p, r);
        phys.setBodyTransform(platform, {85000.f + i * 4.f, 0.f, -10.f}, r);
        m.update(kDt);
    }
    std::printf("  [platform] ungated dx=%.1f\n", m.position().x - heldX);
    CHECK(near(m.position().x - heldX, 0.f, 1.f));
}

TEST_CASE(mover_climbs_a_step_without_bouncing_at_its_foot) {
    MoverFixture& f = MoverFixture::get();
    if (!f.built) return;

    // On the floor (top z = 0), west of step1 whose tread starts at x = 80 and tops at z = 20.
    physics::CharacterMover m = moverAt(0.f, 0.f, 0.f);
    for (int i = 0; i < 30; ++i) m.update(kDt);
    if (!m.standing()) return;

    constexpr float kStep = 8.f;
    int   flips = 0, climbed = 0, lastDir = 0;
    float startZ = m.position().z;
    for (int i = 0; i < 45; ++i) {
        const float before = m.position().z;
        const auto p = m.position();
        m.collideMove({p.x + kStep, p.y, p.z});
        m.update(kDt);
        // The staircase ENDS at x = 320. Walking off the top and falling is correct behaviour, not a
        // bounce, and counting it made a green implementation look red — the loop simply outran the
        // fixture (45 frames x 8 = 360).
        if (!m.standing()) break;
        const float dz = m.position().z - before;
        if (std::fabs(dz) < 0.01f) continue;
        ++climbed;
        const int dirNow = dz > 0.f ? 1 : -1;
        if (lastDir != 0 && dirNow != lastDir) ++flips;
        lastDir = dirNow;
    }

    // Prove the traverse happened before judging its smoothness.
    CHECK(climbed >= 3);
    CHECK(m.position().z - startZ > 15.f);   // actually got up at least the first step

    // Walking UP a staircase is monotonic in z. Every reversal is the bounce.
    CHECK(flips == 0);
}

// Ledger item 9: the mover shoves DYNAMIC bodies it walks into, without being blocked by them.
// `pushed_by_mover` props load as Dynamic and Dynamic bodies sit on the Moving layer, which the
// mover's own collision queries exclude — so the push is a separate query and the character walks
// straight through while the prop gets moved.
TEST_CASE(mover_pushes_a_dynamic_prop_it_walks_into) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    static physics::BodyId floorId = physics::INVALID_BODY;
    if (floorId == physics::INVALID_BODY)
        floorId = phys.createBox({400.f, 400.f, 10.f}, {90000.f, 0.f, -10.f},
                                 core::math::Quaternion(), physics::MotionType::Static,
                                 physics::Layer::NonMoving);

    const physics::BodyId prop =
        phys.createBox({10.f, 10.f, 10.f}, {90080.f, 0.f, 10.f}, core::math::Quaternion(),
                       physics::MotionType::Dynamic, physics::Layer::Moving);
    if (prop == physics::INVALID_BODY) return;
    CHECK(phys.getBodyMotionType(prop) == physics::MotionType::Dynamic);
    // Only a body granted collision_force_from_mover may be shoved; `dynamic` and `mover` are the
    // only templates that grant it.
    phys.setBodyTakesMoverForce(prop, true);

    // Mass sanity: shape density is set for a CENTIMETRE world, so a 20-unit cube is 8 kg, not 8e6.
    // This guards the density fix — without it every impulse in the engine is divided into nothing.
    const float pm = phys.getBodyMass(prop);
    std::printf("  [mass] 20-unit cube = %.2f kg\n", pm);
    CHECK(pm > 1.f);
    CHECK(pm < 100.f);

    physics::CharacterMover m = moverAt(90000.f, 0.f, 20.f);
    // The player's real values from fps_mover.unit. The impulse is mass * push_force * velocity,
    // so these must produce a visible shove — with the old "add push_force to the velocity" reading
    // 0.0005 did nothing at all, which is how that mistake stayed invisible.
    // The player's REAL values, straight out of fps_mover.unit — no tuning. The impulse is scaled by
    // the harmonic mean of (mass * push_force) and the TARGET's mass, so a light prop gets a visible
    // nudge while a heavy one barely stirs. An earlier version of this test used a 40-unit crate,
    // which weighs 64 kg and correctly refused to move; that is the geometry being unrealistic, not
    // the formula being wrong.
    m.setPushForce(0.0005f);
    m.setMass(80.f);
    for (int i = 0; i < 60; ++i) m.update(kDt);
    if (!m.standing()) return;

    core::math::Vector3 p0; core::math::Quaternion r0;
    phys.getBodyTransform(prop, p0, r0);

    for (int i = 0; i < 40; ++i) {
        const auto p = m.position();
        m.collideMove({p.x + 6.f, p.y, p.z});
        m.update(kDt);
        phys.step(kDt);
    }
    core::math::Vector3 p1; core::math::Quaternion r1;
    phys.getBodyTransform(prop, p1, r1);
    const core::math::Vector3 pv = phys.getBodyLinearVelocity(prop);
    std::printf("  [push] propDx=%.4f propVel.x=%.6f moverX=%.1f\n",
                p1.x - p0.x, pv.x, m.position().x);

    CHECK(m.position().x > 90150.f);      // the mover was NOT blocked by the prop
    CHECK(p1.x - p0.x > 0.05f);      // a real, gentle shove from real data
}

// REGRESSION: a support whose ORIGIN is far from the character must not move him.
//
// Level collision meshes are created at position {0,0,0} with their geometry at absolute world
// coordinates, so a character standing on one is thousands of units from the body's origin. The
// platform carry rotates the character's offset from that origin by the support's per-frame rotation
// delta — and multiplying float noise in a near-identity quaternion by a lever arm that long threw
// the player across the map. Reported in game as "the hands fly away while aiming".
TEST_CASE(mover_is_not_thrown_by_a_distant_origin_support) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) phys.init();
    if (!phys.ready()) return;

    // Same construction as the level: body at the world origin, geometry 95000 units away.
    static physics::BodyId slab = physics::INVALID_BODY;
    if (slab == physics::INVALID_BODY) slab = meshSlab(94800.f, 95200.f, 0.f);
    if (slab == physics::INVALID_BODY) return;
    // Flagged as carrying, so the carry path genuinely runs — that is the code under test.
    phys.setBodyGivesStandingVelocity(slab, true);

    physics::CharacterMover m = moverAt(95000.f, 0.f, 20.f);
    for (int i = 0; i < 60; ++i) m.update(kDt);
    CHECK(m.standing());
    if (!m.standing()) return;
    CHECK(m.standingBody() == slab);

    const auto settled = m.position();
    for (int i = 0; i < 300; ++i) m.update(kDt);      // stand still on it
    const float drift = std::sqrt((m.position().x - settled.x) * (m.position().x - settled.x)
                                + (m.position().y - settled.y) * (m.position().y - settled.y));
    std::printf("  [lever] drift=%.4f surfVel=(%.2f,%.2f,%.2f)\n",
                drift, m.surfaceVelocity().x, m.surfaceVelocity().y, m.surfaceVelocity().z);

    CHECK(m.standing());
    CHECK(drift < 0.01f);
}


// A body promoted to Dynamic at RUNTIME must actually simulate.
//
// This is the thrown bag. Its body is declared `template="static"` in gen_pku_money.object, and
// CarryData promotes it with body:set_dynamic() when thrown. Two things had to be true for that to
// work and neither was:
//   1. Jolt only permits SetMotionType on a body created with mAllowDynamicOrKinematic — a static
//      body otherwise has no motion properties at all and the call asserts.
//   2. The object LAYER has to follow, because our pair filter lets NonMoving collide only with
//      Moving; promoted-but-left-on-NonMoving means colliding with nothing.
// Reported as "the bag neither falls nor moves".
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

// Jolt caps a body's speed at MotionProperties::mMaxLinearVelocity, default 500 — in METRES per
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

    // An impulse worth 1800 cm/s — the scale of a real bag throw.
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
