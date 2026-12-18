// PhysicsWorld::sphereCastAll — the swept-sphere analogue of raycastAll.
//
// Why it exists: PlayerStandard's ground check (_update_ground_ray, playerstandard.lua:518-535) is
// NOT a line. It is
//     World:raycast("ray", pos+30, pos-10, "slot_mask", ..., "ray_type", "body mover",
//                   "sphere_cast_radius", 29, "report")
// i.e. a swept SPHERE 58 units across over a 40-unit span that ends 10 below the feet. That width is
// the whole point: it finds a floor under ANY part of the player's footprint, so a mesh seam, a
// grate slot or a platform edge never reads as "no ground". A thin ray at the player's exact (x, y)
// that falls down a seam leaves `_gnd_ray` nil, `_update_foley` (:1090-1106) latches
// `_state_data.in_air`, and `_check_action_jump` (:4033) then refuses to jump at that spot forever
// while walking and shooting keep working — the reported bug.
//
// The *All* form rather than the existing single-hit sphereCast: the Lua binding filters hits AFTER
// the cast (makeRayHit drops bodies with no owning unit, ignored units, hits outside the slot mask,
// and mover-transparent bodies on a "mover" ray) and returns the first survivor. A closest-hit sweep
// would answer nil whenever the nearest contact happens to be one of those, reintroducing exactly
// the class of false "no ground" this fix is about.
#include "test_main.hpp"
#include "physics/PhysicsWorld.hpp"
#include "core/Math/Quaternion.hpp"

#include <cmath>
#include <utility>

using core::math::Vector3;

TEST_CASE(query_only_mover_blocker_does_not_stop_thrown_bag) {
    auto& phys = physics::PhysicsWorld::instance();
    phys.init();
    const core::math::Quaternion rotation;
    const auto blocker = phys.createBox({10.f, 150.f, 1000.f}, {45000.f, 0.f, 500.f},
        rotation, physics::MotionType::Kinematic, physics::Layer::NonMoving);
    phys.setBodyCollisionResponse(blocker, false);
    const auto bag = phys.createBox({5.f, 5.f, 5.f}, {44930.f, 0.f, 500.f},
        rotation, physics::MotionType::Dynamic, physics::Layer::Moving);
    phys.drainContactEvents();
    phys.setBodyCollisionScript(bag, true);
    phys.setBodyVelocity(bag, {300.f, 0.f, 0.f}, {});
    for (int i = 0; i < 30; ++i) phys.step(1.f / 60.f);
    Vector3 pos;
    core::math::Quaternion rot;
    phys.getBodyTransform(bag, pos, rot);
    CHECK(pos.x > 45020.f);
    const auto hits = phys.raycastAll({44900.f, 0.f, 500.f}, {45100.f, 0.f, 500.f});
    bool querySeesBlocker = false;
    for (const auto& hit : hits) if (hit.body == blocker) querySeesBlocker = true;
    CHECK(querySeesBlocker);
    for (const auto& event : phys.drainContactEvents())
        CHECK(event.body != bag || event.other != blocker);
    phys.removeBody(bag);
    phys.removeBody(blocker);
}

// --- Geometry ---------------------------------------------------------------------------------
// Static boxes on the NonMoving layer, built once for the binary (PhysicsWorld is a singleton), in
// the same idiom as charactermover_test.cpp's MoverFixture. Everything lives out at x ~ 5000-7000
// so it can never interact with that fixture's floor/stairs/ramps around the origin.
namespace {
    struct SeamFixture {
        // The seam: two floor slabs whose tops are both at z = 0, with a 20-unit gap between them
        // at x in (4990, 5010). A sphere of radius 29 is 58 across — nearly three times the gap —
        // so it bridges it; a line down x = 5000 falls straight through.
        physics::BodyId slabWest = physics::INVALID_BODY;   // x in [4800, 4990]
        physics::BodyId slabEast = physics::INVALID_BODY;   // x in [5010, 5200]

        // Three stacked plates for the ordering check, tops at z = 200 / 100 / 0.
        physics::BodyId plateTop = physics::INVALID_BODY;
        physics::BodyId plateMid = physics::INVALID_BODY;
        physics::BodyId plateLow = physics::INVALID_BODY;

        bool built = false;

        static SeamFixture& get() {
            static SeamFixture f;
            f.ensure();
            return f;
        }

        void ensure() {
            if (built) return;
            auto& phys = physics::PhysicsWorld::instance();
            if (!phys.ready()) phys.init();
            if (!phys.ready()) return;          // leaves built=false; the cases below skip themselves

            const core::math::Quaternion noRot;
            const auto box = [&](const Vector3& half, const Vector3& pos) {
                return phys.createBox(half, pos, noRot, physics::MotionType::Static,
                                      physics::Layer::NonMoving);
            };

            // Tops at z = 0 (half-thickness 10, centre z = -10). Half-width 95 about x = 4895 and
            // x = 5105 leaves the seam at x in (4990, 5010): 20 units wide.
            slabWest = box({95.f, 100.f, 10.f}, {4895.f, 0.f, -10.f});
            slabEast = box({95.f, 100.f, 10.f}, {5105.f, 0.f, -10.f});

            // Stack at x = 6000, well clear of the seam. Plates 10 thick, tops 200 / 100 / 0.
            plateTop = box({100.f, 100.f, 5.f}, {6000.f, 0.f, 195.f});
            plateMid = box({100.f, 100.f, 5.f}, {6000.f, 0.f,  95.f});
            plateLow = box({100.f, 100.f, 5.f}, {6000.f, 0.f,  -5.f});
            built = true;
        }
    };

    // --- Mesh geometry ---------------------------------------------------------------------------
    // The boxes above never touch the triangle-mesh path, and the in-game failure is a MESH seam:
    // level collision comes from `mesh_mopp`/`mesh` passthroughs (Scene.cpp:1110-1136), not from
    // primitives. That path is what makes `mBackFaceModeTriangles = CollideWithBackFaces` matter, so
    // it needs its own fixture.
    //
    // Winding is deliberately INVERTED here, matching the real assets: the render geometry these
    // collision meshes are built from is authored for FrontCounterClockwise (ShaderManager), so a
    // triangle's own normal (b-a) x (c-a) points INTO the solid. Building the boxes with textbook
    // outward CCW winding would produce meshes that behave the way Jolt expects by default and prove
    // nothing about the back-face setting. `meshBox` therefore emits every face outward-CCW and then
    // swaps two indices per triangle, so the shipped orientation is exactly the wrong one.
    physics::BodyId meshBox(const Vector3& lo, const Vector3& hi) {
        auto& phys = physics::PhysicsWorld::instance();
        const float v[8 * 3] = {
            lo.x, lo.y, lo.z,   hi.x, lo.y, lo.z,   hi.x, hi.y, lo.z,   lo.x, hi.y, lo.z,
            lo.x, lo.y, hi.z,   hi.x, lo.y, hi.z,   hi.x, hi.y, hi.z,   lo.x, hi.y, hi.z,
        };
        // Outward-facing CCW triangles: top(+Z) bottom(-Z) front(-Y) back(+Y) left(-X) right(+X).
        uint32_t idx[12 * 3] = {
            4,5,6,  4,6,7,   0,2,1,  0,3,2,   0,1,5,  0,5,4,
            3,7,6,  3,6,2,   0,4,7,  0,7,3,   1,2,6,  1,6,5,
        };
        for (size_t t = 0; t < 12; ++t) std::swap(idx[t*3+1], idx[t*3+2]);   // invert the winding
        return phys.createMeshBody(v, 8, idx, 36, {0.f, 0.f, 0.f}, core::math::Quaternion(),
                                   physics::Layer::NonMoving);
    }

    struct MeshFixture {
        // The seam, in mesh form: two slabs whose tops are both at z = 0 with a 20-unit gap at
        // x in (7990, 8010). Same numbers as the box seam so the two cases are directly comparable.
        physics::BodyId meshWest = physics::INVALID_BODY;   // x in [7800, 7990]
        physics::BodyId meshEast = physics::INVALID_BODY;   // x in [8010, 8200]

        // The start-overlapping pair (I3), out at x ~ 9000: a floor the sweep reaches part way down
        // and a wall standing 20 units to its side — inside the 29 radius, so the sphere already
        // intersects the wall at t = 0.
        physics::BodyId meshFloor = physics::INVALID_BODY;  // x in [8900, 9010], top z = 0
        physics::BodyId meshWall  = physics::INVALID_BODY;  // x in [9020, 9040], z in [-20, 200]

        bool built = false;

        static MeshFixture& get() {
            static MeshFixture f;
            f.ensure();
            return f;
        }

        void ensure() {
            if (built) return;
            auto& phys = physics::PhysicsWorld::instance();
            if (!phys.ready()) phys.init();
            if (!phys.ready()) return;

            meshWest = meshBox({7800.f, -100.f, -20.f}, {7990.f, 100.f, 0.f});
            meshEast = meshBox({8010.f, -100.f, -20.f}, {8200.f, 100.f, 0.f});

            meshFloor = meshBox({8900.f, -100.f, -20.f}, {9010.f, 100.f, 0.f});
            meshWall  = meshBox({9020.f, -100.f, -20.f}, {9040.f, 100.f, 200.f});
            built = meshWest != physics::INVALID_BODY && meshEast != physics::INVALID_BODY
                 && meshFloor != physics::INVALID_BODY && meshWall != physics::INVALID_BODY;
        }
    };

    // Only static level geometry, the mask the mover's ground probe uses.
    constexpr uint32_t kStaticMask = 1u << uint32_t(physics::Layer::NonMoving);

    bool listHas(const std::vector<physics::RaycastHit>& hits, physics::BodyId id) {
        for (const auto& h : hits) if (h.body == id) return true;
        return false;
    }
}

// THE CASE THE WHOLE TASK EXISTS FOR. The contrast is asserted in ONE test on purpose: a case that
// only checked "the sphere hits" would still pass if sphereCastAll quietly degenerated into
// something that reports everything, and a case that only checked "the ray misses" would prove
// nothing about the sweep. Both casts run over the identical segment down the middle of the seam.
//
// Numbers: seam gap 20 units wide (x in (4990, 5010)); probe down x = 5000, y = 0, from z = +30 to
// z = -10 (the Lua span verbatim); sphere radius 29, i.e. a 58-wide sweep against a 20-wide gap.
// At the start of the sweep the sphere is clear of both slabs — its centre is sqrt(10^2 + 30^2) =
// 31.6 from the nearest slab corner, outside the 29 radius — so any hit is genuinely SWEPT into,
// not an initial overlap the query happened to report.
TEST_CASE(spherecast_bridges_a_seam_a_ray_falls_through) {
    SeamFixture& f = SeamFixture::get();
    CHECK(f.built);
    if (!f.built) return;

    auto& phys = physics::PhysicsWorld::instance();
    const Vector3 from(5000.f, 0.f,  30.f);
    const Vector3 to  (5000.f, 0.f, -10.f);

    // A thin ray down the seam finds nothing: this is the in-game failure being reproduced.
    const physics::RaycastHit thin = phys.raycast(from, to, kStaticMask);
    CHECK(!thin.hit);
    const std::vector<physics::RaycastHit> thinAll = phys.raycastAll(from, to, kStaticMask);
    CHECK(thinAll.empty());

    // The 58-wide sphere the original ground check actually sweeps cannot fall through a 20-wide
    // gap: it lands on the slab lips either side.
    const std::vector<physics::RaycastHit> swept = phys.sphereCastAll(from, to, 29.f, kStaticMask);
    CHECK(!swept.empty());
    CHECK(listHas(swept, f.slabWest) || listHas(swept, f.slabEast));
    // And the contact is on the floor plane, not somewhere the sweep wandered off to.
    if (!swept.empty()) {
        CHECK(swept[0].hit);
        CHECK(swept[0].fraction >= 0.f && swept[0].fraction <= 1.f);
        CHECK(swept[0].normal.z > 0.5f);          // an upward-facing floor
    }
}

// Near to far, the ordering every caller assumes when it breaks on the first acceptable hit (the
// binding walks this list and returns the first that survives makeRayHit's filtering). Cast DOWN
// past the stack, so the correct order is top plate, middle plate, bottom plate.
//
// The column is placed 10 units OUTSIDE the plates' x span ([5900, 6100], probe at x = 6110) rather
// than through their middle: a thin ray there hits nothing, so this case fails as loudly as the seam
// one if the radius is ignored. Only the 20-radius sphere reaches over the edges to touch all three.
TEST_CASE(spherecast_all_reports_hits_near_to_far) {
    SeamFixture& f = SeamFixture::get();
    if (!f.built) return;

    auto& phys = physics::PhysicsWorld::instance();
    const Vector3 from(6110.f, 0.f, 400.f), to(6110.f, 0.f, -60.f);
    CHECK(phys.raycastAll(from, to, kStaticMask).empty());        // the line misses past the edge

    const std::vector<physics::RaycastHit> hits = phys.sphereCastAll(from, to, 20.f, kStaticMask);

    CHECK_EQ(hits.size(), size_t(3));
    if (hits.size() != 3) return;
    CHECK_EQ(hits[0].body, f.plateTop);
    CHECK_EQ(hits[1].body, f.plateMid);
    CHECK_EQ(hits[2].body, f.plateLow);
    // Fractions must increase with distance, and the geometric spacing must show through them:
    // the plates are 100 apart over a 460-long sweep, so consecutive fractions differ by ~0.217.
    CHECK(hits[0].fraction < hits[1].fraction);
    CHECK(hits[1].fraction < hits[2].fraction);
    CHECK(std::fabs((hits[1].fraction - hits[0].fraction) - 100.f / 460.f) < 0.03f);
}

// Radius 0 or negative DEGENERATES TO THE RAY rather than being rejected. That is the deliberate
// choice: `sphere_cast_radius` defaults to 0 when the caller omits it, and the raycast settings
// store the parameter as a plain float with no separate "is a sphere cast" flag — a zero-radius
// sphere IS the line. Making it an error would turn every ordinary raycast into a failed query.
// Asserted against the seam, where ray and sphere provably disagree: a degenerate radius must
// reproduce the MISS.
TEST_CASE(spherecast_zero_or_negative_radius_degenerates_to_the_ray) {
    SeamFixture& f = SeamFixture::get();
    if (!f.built) return;

    auto& phys = physics::PhysicsWorld::instance();
    const Vector3 from(5000.f, 0.f,  30.f);
    const Vector3 to  (5000.f, 0.f, -10.f);

    CHECK(phys.sphereCastAll(from, to,  0.f, kStaticMask).empty());
    CHECK(phys.sphereCastAll(from, to, -5.f, kStaticMask).empty());
    // Same segment, radius 29: hits. Without this the two lines above would also pass for a
    // function that returns an empty list unconditionally.
    CHECK(!phys.sphereCastAll(from, to, 29.f, kStaticMask).empty());

    // Off the seam, over solid slab, the degenerate form must still behave as the ray does — it is
    // a line, not a no-op. x = 4900 is 90 inside the west slab's span.
    const Vector3 solidFrom(4900.f, 0.f,  30.f), solidTo(4900.f, 0.f, -10.f);
    const std::vector<physics::RaycastHit> degenerate =
        phys.sphereCastAll(solidFrom, solidTo, 0.f, kStaticMask);
    CHECK_EQ(degenerate.size(), phys.raycastAll(solidFrom, solidTo, kStaticMask).size());
    CHECK(listHas(degenerate, f.slabWest));
}

// Empty space answers with an empty list, not a phantom contact. A sweep that reported something
// here would make the ground check believe there is a floor everywhere, which is the opposite
// failure and just as bad (the player could jump mid-fall).
TEST_CASE(spherecast_all_misses_into_an_empty_list) {
    SeamFixture& f = SeamFixture::get();
    if (!f.built) return;

    auto& phys = physics::PhysicsWorld::instance();
    // High above the stack, sweeping sideways through nothing at all.
    CHECK(phys.sphereCastAll({6000.f, 0.f, 2000.f}, {6400.f, 0.f, 2000.f}, 29.f, kStaticMask).empty());
    // And a downward probe out past the east slab's end, where the floor stops (slabs end x = 5200).
    CHECK(phys.sphereCastAll({5600.f, 0.f, 30.f}, {5600.f, 0.f, -10.f}, 29.f, kStaticMask).empty());
}

// THE IN-GAME SCENARIO, on the geometry it actually happens on. The box seam above proves the sweep
// is wide; this proves the sweep also SEES level collision, which arrives as inverted-winding
// triangle meshes and is reached through a completely different Jolt code path (CastShape vs a
// MeshShape, gated by mBackFaceModeTriangles) than a box's convex hull. Flip that setting to
// IgnoreBackFaces and the boxes above still pass while this one goes empty — which is precisely the
// shape of the shipped bug, where a thin ray found the floor everywhere except over a seam.
//
// Numbers mirror the box seam exactly so the comparison is honest: gap 20 wide (x in (7990, 8010)),
// probe straight down x = 8000 from z = +30 to z = -10, radius 29 (a 58-wide sweep). At t = 0 the
// sphere centre is sqrt(10^2 + 30^2) = 31.6 from the nearer slab's top corner, i.e. outside the 29
// radius, so the contact is genuinely swept into and not an initial overlap.
TEST_CASE(spherecast_bridges_a_mesh_seam_a_ray_falls_through) {
    MeshFixture& f = MeshFixture::get();
    CHECK(f.built);
    if (!f.built) return;

    auto& phys = physics::PhysicsWorld::instance();
    const Vector3 from(8000.f, 0.f,  30.f);
    const Vector3 to  (8000.f, 0.f, -10.f);

    // The line down the seam finds nothing — the mesh version of the reported failure.
    CHECK(!phys.raycast(from, to, kStaticMask).hit);
    CHECK(phys.raycastAll(from, to, kStaticMask).empty());

    // The sphere the ground check really sweeps cannot fall through a 20-wide gap.
    const std::vector<physics::RaycastHit> swept = phys.sphereCastAll(from, to, 29.f, kStaticMask);
    CHECK(!swept.empty());
    CHECK(listHas(swept, f.meshWest) || listHas(swept, f.meshEast));
    if (swept.empty()) return;

    CHECK(swept[0].hit);
    // The sphere touches both slab lips at the same instant: centre (8000, 0, z) is 29 from the
    // corner (7990, 0, 0) when z = sqrt(29^2 - 10^2) = 27.203, i.e. fraction (30 - 27.203) / 40 =
    // 0.0699. Strictly inside (0, 1) — swept into, not an overlap at t = 0 and not a phantom.
    CHECK(swept[0].fraction > 0.01f);
    CHECK(std::fabs(swept[0].fraction - 0.0699f) < 0.005f);
    CHECK(swept[0].fraction < 1.f);

    // A MESH reports one contact per triangle rather than the single merged contact a box's convex
    // hull gives, so this instant produces FOUR hits at the same fraction: an upward (+Z) contact on
    // each slab's top face and a lateral (+/-X) one on each slab's inner wall, all at the corner.
    // Ordering within a tie is Jolt's, so the assertion is over the whole tied group: what matters
    // to the ground check is that a floor-facing contact on the lip is in there, at z = 0.
    bool floorAtTheLip = false;
    for (const auto& h : swept) {
        if (h.fraction > swept[0].fraction + 0.001f) break;
        if (h.normal.z > 0.5f && std::fabs(h.point.z) < 0.5f) floorAtTheLip = true;
    }
    CHECK(floorAtTheLip);
}

// The normal's SIGN on inverted-winding mesh, asserted concretely rather than through abs().
//
// This is the one place the two cast paths are known to disagree, so it is worth pinning. raycastAll
// reads GetWorldSpaceSurfaceNormal, the raw triangle normal, which on our meshes points INTO the
// solid — a floor reports about -1. sphereCastAll derives its normal from -mPenetrationAxis, and
// Jolt's mActiveEdgeMode defaults to CollideOnlyWithActive, so ActiveEdges::FixNormal snaps the
// contact back to the face normal fed as `back_facing ? tri_n : -tri_n`. That conditional is what
// makes the swept result winding-INDEPENDENT: a floor answers +Z whichever way its triangles wind.
//
// So the assertion is normal.z ~ +1, on geometry whose triangles say -1. The probe is at x = 7900,
// 100 units inside the west slab and well clear of the seam, so a whole face is under the sphere.
TEST_CASE(spherecast_normal_points_up_on_an_inverted_winding_mesh_floor) {
    MeshFixture& f = MeshFixture::get();
    if (!f.built) return;

    auto& phys = physics::PhysicsWorld::instance();
    const Vector3 from(7900.f, 0.f,  30.f);
    const Vector3 to  (7900.f, 0.f, -10.f);

    const std::vector<physics::RaycastHit> swept = phys.sphereCastAll(from, to, 29.f, kStaticMask);
    CHECK(!swept.empty());
    if (swept.empty()) return;
    CHECK_EQ(swept[0].body, f.meshWest);
    // Not abs(): the sign is the content of this test.
    CHECK(swept[0].normal.z > 0.99f);
    CHECK(std::fabs(swept[0].normal.x) < 0.01f);
    CHECK(std::fabs(swept[0].normal.y) < 0.01f);
    // Contact on the top face, and a fraction consistent with it: the centre stops at z = 29, so
    // (30 - 29) / 40 = 0.025.
    CHECK(std::fabs(swept[0].point.z) < 0.5f);
    CHECK(std::fabs(swept[0].fraction - 0.025f) < 0.01f);

    // The ray path over the SAME triangle is deliberately NOT asserted. It reports the raw triangle
    // normal, so it comes back pointing down; that inversion is a tracked defect of raycastAll, not
    // of this function, and pinning it here would freeze the bug into the suite.
    std::printf("  [MESHNORM] sphere normal.z=%.4f  ray normal.z=%.4f\n",
                double(swept[0].normal.z),
                phys.raycastAll(from, to, kStaticMask).empty()
                    ? 0.0 : double(phys.raycastAll(from, to, kStaticMask)[0].normal.z));
}

// CHARACTERIZATION (review finding I3): what a sweep does about a MESH body it already overlaps at
// t = 0. Convex bodies are covered by mBackFaceModeConvex staying IgnoreBackFaces, whose
// contact_normal.Dot(direction) > 0 test throws away a purely lateral overlap. Meshes have no such
// gate, because CollideWithBackFaces is exactly the switch that disables it — so the expectation is
// that an overlapped wall reports at fraction 0 and, after Sort(), sorts AHEAD of the real floor.
//
// Geometry: probe (9000, 0, 60) -> (9000, 0, -10), radius 29. The floor's top face is z = 0 and the
// sphere's underside starts at z = 31, so the floor is genuinely swept into at fraction
// (60 - 29) / 70 = 0.443. The wall's near face is x = 9020, only 20 from the centre line, so the
// sphere intersects it before the sweep begins and stays inside it the whole way down.
//
// OBSERVED, and it is what the analysis predicted: the list opens with two wall contacts at
// fraction exactly 0, normal (+1, 0, 0), point (9020, *, *) — a lateral face beside the sweep, not
// under it — and the real floor lands third at fraction 0.4429 with normal (0, 0, +1). A mesh
// reports one contact per triangle, so bodies appear several times over (the floor also shows up at
// its side face x = 9010 and its underside z = -20 further down the sweep).
//
// VERDICT: benign today, worth knowing about. _update_foley only asks whether _gnd_ray EXISTS, and
// a player standing against a wall on a floor genuinely is grounded, so the jump gate this fix was
// written for is answered correctly. _gnd_ray.position being a lateral wall point matters only for
// the nav point networked at playerstandard.lua:4159 and check_end_climbing (:4585) — both reached
// through Unit:raycast, which is not bound at all, so neither can observe this yet. If it ever
// does, the fix is to drop hits whose normal opposes the sweep direction on the MESH path (the
// gate mBackFaceModeConvex = IgnoreBackFaces already gives convex bodies for free), NOT to change
// the back-face mode — that is what makes the sweep see our inverted meshes in the first place.
TEST_CASE(spherecast_reports_a_mesh_body_overlapped_at_the_start_of_the_sweep) {
    MeshFixture& f = MeshFixture::get();
    if (!f.built) return;

    auto& phys = physics::PhysicsWorld::instance();
    const Vector3 from(9000.f, 0.f, 60.f);
    const Vector3 to  (9000.f, 0.f, -10.f);

    const std::vector<physics::RaycastHit> swept = phys.sphereCastAll(from, to, 29.f, kStaticMask);
    CHECK(!swept.empty());
    if (swept.empty()) return;

    for (size_t i = 0; i < swept.size(); ++i)
        std::printf("  [I3] hit %zu body=%u %s fraction=%.4f normal=(%.3f,%.3f,%.3f) point=(%.1f,%.1f,%.1f)\n",
                    i, unsigned(swept[i].body),
                    swept[i].body == f.meshWall ? "WALL" : (swept[i].body == f.meshFloor ? "floor" : "?"),
                    double(swept[i].fraction),
                    double(swept[i].normal.x), double(swept[i].normal.y), double(swept[i].normal.z),
                    double(swept[i].point.x), double(swept[i].point.y), double(swept[i].point.z));

    // Both bodies are reported: the floor is swept into, the wall was already overlapping.
    CHECK(listHas(swept, f.meshFloor));
    CHECK(listHas(swept, f.meshWall));
    // The floor's FIRST contact is the geometric one, wherever in the list it lands. (Later floor
    // entries are its other triangles — the side face at x = 9010 and the underside at z = -20 —
    // which the sphere reaches further down; a mesh reports every triangle it touches.)
    for (const auto& h : swept)
        if (h.body == f.meshFloor) {
            CHECK(std::fabs(h.fraction - 31.f / 70.f) < 0.02f);
            CHECK(h.normal.z > 0.5f);
            break;
        }
    // The overlapped wall reports at the very start of the sweep and therefore sorts first.
    CHECK_EQ(swept[0].body, f.meshWall);
    CHECK(swept[0].fraction < 0.001f);
}
