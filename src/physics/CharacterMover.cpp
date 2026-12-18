#include "CharacterMover.hpp"
#include "PhysicsWorld.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace physics {

    // Mover queries hit only static level geometry (NON_MOVING = object layer 0, bit 0), never the
    // character/ragdoll bodies (MOVING) — otherwise the ground ray snaps to the player's own capsule.
    static constexpr uint32_t kStaticMask = 1u << 0;

    // Solver tuning lives in CharacterMoverOptions (defaults preserve the centimetre player
    // profile: step height 40, magnetize drop 30, rest tolerance 2, contact skin 1.1, sweep backoff
    // 1, ignore-below 1). The resting-gap invariant (contactSkin > startBackoff) is enforced by the
    // constructor, falling back to the default pair if a profile supplies an invalid combination.
    CharacterMover::CharacterMover(const CharacterMoverOptions& options) {
        const CharacterMoverOptions defaults;
        CharacterMoverOptions cfg = options;
        cfg.radius = cfg.radius > 0.f ? cfg.radius : defaults.radius;
        cfg.height = cfg.height > 0.f ? cfg.height : defaults.height;
        if (!(cfg.restitution > 0.f)) cfg.restitution = 0.f;
        if (!(cfg.pushForce > 0.f)) cfg.pushForce = 0.f;
        if (!(cfg.mass > 0.f)) cfg.mass = 0.f;
        if (!(cfg.damping > 0.f)) cfg.damping = 0.f;
        if (!(cfg.dampStanding > 0.f)) cfg.dampStanding = 0.f;
        if (!(cfg.stepHeight >= 0.f)) cfg.stepHeight = defaults.stepHeight;
        if (!(cfg.magnetizeDrop >= 0.f)) cfg.magnetizeDrop = defaults.magnetizeDrop;
        if (!(cfg.restTolerance >= 0.f)) cfg.restTolerance = defaults.restTolerance;
        if (!(cfg.landingProbeBelow >= 0.f)) cfg.landingProbeBelow = defaults.landingProbeBelow;
        if (!(cfg.contactSkin > 0.f)) cfg.contactSkin = defaults.contactSkin;
        if (!(cfg.ignoreBelow >= 0.f)) cfg.ignoreBelow = defaults.ignoreBelow;
        if (!(cfg.startBackoff >= 0.f)) cfg.startBackoff = defaults.startBackoff;
        if (!(cfg.seamNudge >= 0.f)) cfg.seamNudge = defaults.seamNudge;
        if (!(cfg.pushBias >= 0.f)) cfg.pushBias = defaults.pushBias;
        if (!(cfg.minDepenetrationDepth >= 0.f)) cfg.minDepenetrationDepth = defaults.minDepenetrationDepth;
        if (!(cfg.maxLateralDrift >= 0.f)) cfg.maxLateralDrift = defaults.maxLateralDrift;
        if (cfg.depenetrationPasses <= 0) cfg.depenetrationPasses = defaults.depenetrationPasses;
        if (cfg.slideIterations <= 0) cfg.slideIterations = defaults.slideIterations;
        if (!(cfg.contactSkin > cfg.startBackoff)) {
            cfg.contactSkin = defaults.contactSkin;
            cfg.startBackoff = defaults.startBackoff;
        }
        m_options = cfg;

        m_gravity = cfg.gravity;
        m_radius = cfg.radius;
        m_height = cfg.height;
        constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
        m_walkableNormalZ = std::cos(cfg.maxFloorAngleDegrees * kDegToRad);
        m_hardNormalZ = cfg.maxHardFloorAngleDegrees >= 0.f
            ? std::cos(cfg.maxHardFloorAngleDegrees * kDegToRad) : 0.f;
        m_restitutionSqrt = cfg.restitution > 0.f ? std::sqrt(cfg.restitution) : 0.f;
        m_pushForce = cfg.pushForce;
        m_mass = cfg.mass;
        m_damping = cfg.damping;
        m_dampStanding = cfg.dampStanding;
    }

    // Sweep the mover capsule and report the distance it may travel along `dir`.
    // Returns false when nothing blocks within `dist`. `ignore` is the mover's personal skip set;
    // passing it (even empty) also engages PhysicsWorld's global mover-transparency filter.
    static bool sweepBody(PhysicsWorld& phys, const core::math::Vector3& centre,
                          const core::math::Vector3& dir, float dist,
                          float radius, float halfHeight, float walkableZ, float& outAllowed,
                          core::math::Vector3& outNormal,
                          const std::vector<BodyId>& ignore,
                          const CharacterMoverOptions& options,
                          BodyId* outBody = nullptr) {
        // The cast is extended by startBackoff at BOTH ends: `start = from - dir` and
        // `end = to + dir`. The far extension lets the sweep see the surface the capsule is about
        // to ENTER, so the move can stop contactSkin short of it instead of arriving flush against
        // it and depending on the next frame's contact handling to notice. Anything found past the
        // requested distance is rejected below, so the extension widens what is SEEN without
        // widening what is travelled.
        const core::math::Vector3 from = centre - dir * options.startBackoff;
        const core::math::Vector3 to   = centre + dir * (dist + options.startBackoff);
        const RaycastHit h = phys.capsuleCast(from, to, radius, halfHeight, kStaticMask, &ignore);
        if (!h.hit) return false;

        // A RISING sweep must never be stopped by the floor it is standing on. startBackoff begins
        // the cast behind the current position, which puts the capsule bottom inside that floor;
        // against a convex body the start-overlap reports nothing (IgnoreBackFaces,
        // mReturnDeepestPoint false), but a MESH is swept with CollideWithBackFaces — the only way
        // our inverted-winding geometry is visible at all — and so reports a contact at the FEET. It
        // then fails every escape below: the step/ramp exemption is gated on |dir.z| < 0.5, and
        // into = normal.z = -1 clears the grazing test. allowed became 0 and the caller zeroed the
        // jump impulse on frame one, in the open, with clear air overhead.
        // The normal cannot arbitrate this: inverted winding makes a floor report -1 and a ceiling
        // +1 just as readily, which is why the sign-agnostic tests elsewhere exist. The contact's
        // HEIGHT can: anything a rising capsule may legitimately bump lies on its upper cap, at
        // least (halfHeight - radius) above the centre, while the floor underfoot is a full
        // half-height below it. Comparing against the centre leaves that margin unused on both
        // sides rather than tuning a threshold.
        // With restOn() keeping the feet a skin above the floor, a SETTLED mover no longer reaches
        // this case at all. It is kept for the states where the gap does not hold yet: the frame a
        // mover is created (setPosition puts the feet wherever the caller says, flush or inside),
        // and any frame a depenetration push leaves the capsule touching.
        if (dir.z > 0.5f && h.point.z < centre.z) return false;

        if (outBody) *outBody = h.body;

        // Distance measured from the real start, not from the backed-off one. The span is now the
        // requested distance plus BOTH extensions.
        const float travelled = h.fraction * (dist + 2.f * options.startBackoff) - options.startBackoff;
        // Past the requested move plus a contact skin: seen by the far extension but not reached by
        // this step, so it is not an obstacle yet.
        if (travelled >= dist + options.contactSkin) return false;
        // A contact within a centimetre is a touch, not something to stop short of — but WHAT it
        // touches decides the response. This is the horizontal sweep (its capsule starts a step above
        // the feet, so it never reaches the floor); a near-vertical normal here is a step/ramp nose
        // rising into the sweep band, and the step probe owns that climb — reporting it as a wall
        // would freeze the walk, so keep ignoring it. A near-HORIZONTAL normal is a WALL the capsule
        // is pressed flush against: the old code reported "no obstacle" for it too, which let
        // collideMove teleport straight to target THROUGH the wall and lean on the depenetration pass
        // to bounce the body back out. That bounce is framerate-dependent (small per-frame steps punch
        // in and get shoved back, netting ~1 cm of progress — the "can't pass until the FPS drops"
        // stall) and, when depenetration cannot resolve in one frame, is exactly how the body ends up
        // through a wall or under a floor. Block the wall at allowed 0 so the move clamps and slides
        // along it instead.
        if (travelled < options.ignoreBelow) {
            // The step/ramp exemption belongs to the HORIZONTAL sweep, where a near-vertical normal
            // at close range is a step nose the step probe owns. A vertical cast has no such
            // counterpart: a flat ceiling's normal is near-vertical too, and waving it through would
            // let a rising capsule clip straight through the roof.
            if (std::abs(dir.z) < 0.5f && std::abs(h.normal.z) >= walkableZ) return false;  // step/ramp: step probe owns it
            // A wall the capsule is flush against blocks ONLY when we are moving INTO it. Sliding
            // ALONG it (dir ⟂ normal) or away from it must stay free — otherwise the very slide this
            // block enables would be killed when its own re-sweep sees the same contact, freezing
            // parallel motion exactly as before. Mesh bodies report inverted normals (see findGround),
            // so test the magnitude of the into-surface component, not its sign.
            const float into = dir.x * h.normal.x + dir.y * h.normal.y + dir.z * h.normal.z;
            if (std::abs(into) < 0.2f) return false;                     // grazing/parallel: let it slide
            outAllowed = 0.f;                                            // driving into the wall: stop
            outNormal = h.normal;
            return true;
        }
        outAllowed = std::max(travelled - options.contactSkin, 0.f);
        outNormal = h.normal;
        return true;
    }

    // Push the body out of anything it is buried in:
    // overlap the capsule, then move along each contact normal by its depth plus a small bias.
    // Returns true when a contact faced up enough to stand on, and reports that surface's normal.
    // `standing` is derived from exactly this query rather than from a downward ray.
    static bool depenetrate(PhysicsWorld& phys, core::math::Vector3& pos, float capsuleBottom,
                            float radius, float halfHeight, float walkableZ,
                            core::math::Vector3& outGroundNormal,
                            const std::vector<BodyId>& ignore,
                            const core::math::Vector3& motion,
                            bool standing, const core::math::Vector3& groundNormal,
                            const CharacterMoverOptions& options) {
        // Standing on the floor IS an overlap of depth ~0. Pushing on those would lift the body a
        // little every frame and the character would slowly float away, so only genuine burial
        // counts.
        const float pushBias = options.pushBias;
        const float minDepth = options.minDepenetrationDepth;
        bool grounded = false;
        for (int pass = 0; pass < options.depenetrationPasses; ++pass) {
            const core::math::Vector3 centre = pos + core::math::Vector3(0, 0, capsuleBottom + halfHeight);
            const auto contacts = phys.overlapCapsule(centre, radius, halfHeight, kStaticMask, &ignore);
            if (contacts.empty()) break;

            // ONE push per pass, not the sum of every contact — apply only the first contact the
            // motion has not already resolved. Summing makes corners throw the character.
            core::math::Vector3 push(0.f, 0.f, 0.f);
            bool pushed = false;
            for (const auto& c : contacts) {
                // Never push the character DOWN. The capsule rests on the floor by design, and the
                // overlap query sees back faces (needed to climb out when buried), so a resting
                // floor contact can report real depth. Acting on it shoved the body downwards every
                // frame — it fought walking, and crouching turned into being slammed down and
                // snapped back.
                if (c.normal.z < -0.5f) continue;
                // A resting contact still tells us what we are standing on, even though it must
                // not push. Same sign-agnostic test as findGround: mesh bodies report inverted
                // normals (see there).
                if (std::abs(c.normal.z) >= walkableZ) {
                    grounded = true;
                    outGroundNormal = c.normal;
                }
                if (c.depth <= minDepth || pushed) continue;

                core::math::Vector3 p(c.normal.x, c.normal.y, c.normal.z);
                // While STANDING, a push aimed DOWN into the ground is projected onto the ground
                // plane instead (`if (-push.z > groundNormal.z) push -= n*dot(push,n)`).
                // Read the condition carefully: on FLAT ground (normal.z = 1) it can never fire,
                // since -push.z > 1 is impossible for a unit vector. It is a SLOPE rule — on a
                // 60-degree face (normal.z = 0.5) it fires once the push points more than 30 degrees
                // below horizontal — and it stops depenetration driving the character into the face
                // it is standing on. It does NOT address the upward lifts of 0.72 and 1.14 seen in
                // game; those remain unexplained and are not what this is for.
                if (standing) {
                    if (-p.z > groundNormal.z) {
                        const float dot = p.x * groundNormal.x + p.y * groundNormal.y
                                        + p.z * groundNormal.z;
                        p.x -= groundNormal.x * dot;
                        p.y -= groundNormal.y * dot;
                        p.z -= groundNormal.z * dot;
                    }
                }

                // Lengthen by pushBias, then drop the part the frame's motion already covers.
                const float pl = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
                if (pl < 1e-4f) continue;
                p = p * ((c.depth + pushBias) / pl);
                const float pp = p.x * p.x + p.y * p.y + p.z * p.z;
                const float covered = p.x * motion.x + p.y * motion.y + p.z * motion.z;
                if (covered >= pp) continue;          // the walk already resolved this contact
                push = p * (1.f - covered / pp);
                pushed = true;
            }
            if (!pushed) break;
            pos = pos + push;
        }
        return grounded;
    }

    // Highest walkable surface under (x, y) between zTop and zBottom. Returns false when the probe
    // finds only walls/ceilings. raycastAll is sorted near-to-far, i.e. downward from zTop, so the
    // first walkable hit IS the highest one.
    // PETROL_MOVER_DEBUG, read once. Gates the extra gathering in findGround below so an untraced
    // build keeps the fast early-out and never scans past the first walkable hit.
    static bool moverDebugOn() {
        static const bool on = std::getenv("PETROL_MOVER_DEBUG") != nullptr;
        return on;
    }

    // `outBody` / `outCount` are diagnostics: the body the probe settled on, and HOW MANY walkable
    // surfaces the window contained. A count above one means the probe had a choice — two floors
    // stacked under the same (x, y) — which is the signature of duplicated level collision and the
    // one thing a single-surface fixture can never reproduce.
    static bool findGround(PhysicsWorld& phys, float x, float y, float zTop, float zBottom,
                           float& outZ, float walkableZ, const std::vector<BodyId>& ignore,
                           float footRadius, float fallbackMaxZ, float bodyHalfH,
                           const CharacterMoverOptions& options,
                           core::math::Vector3* outNormal = nullptr,
                           BodyId* outBody = nullptr, int* outCount = nullptr,
                           float* outSecondZ = nullptr) {
        // `castRadius` 0 is the straight probe; a positive one sweeps a sphere, which is what makes
        // the fallback below orientation-independent.
        auto searchGround = [&](float px, float py, float castRadius, float minZ, float maxZ) -> bool {
            bool found = false;
            if (outCount) *outCount = 0;
            for (const auto& h : phys.sphereCastAll({px, py, zTop}, {px, py, zBottom}, castRadius,
                                                    kStaticMask, &ignore)) {
                if (h.point.z > maxZ || h.point.z < minZ) continue;
                // Test how HORIZONTAL the surface is, not which way it faces. Triangle-mesh bodies are
                // built from render geometry whose winding we deliberately inverted for the rasterizer
                // (ShaderManager sets FrontCounterClockwise), so their normals point into the solid and
                // a floor reports normal.z = -1. Requiring a positive z rejected exactly those floors
                // and the character dropped through them — mesh-collided rooms only, since box
                // primitives are unaffected.
                if (std::abs(h.normal.z) < walkableZ) continue;
                if (outCount) ++*outCount;
                // Keep scanning after the first hit ONLY to count and to record the runner-up; the
                // first walkable hit stays authoritative.
                if (found) {
                    if (outSecondZ && *outCount == 2) *outSecondZ = h.point.z;
                    continue;
                }
                found = true;
                outZ = h.point.z;
                if (outBody) *outBody = h.body;
                // Hand back the surface orientation, sign-corrected. Mesh bodies report an inverted
                // normal (see above), and the caller uses this to walk ALONG the plane, where the
                // sign is not optional the way a walkability magnitude test makes it.
                if (outNormal) *outNormal = h.normal.z < 0.f
                    ? core::math::Vector3(-h.normal.x, -h.normal.y, -h.normal.z) : h.normal;
                if (!outCount && !outSecondZ) return true;   // nothing left to gather
            }
            return found;
        };
        // PRIMARY PROBE: sweep the mover's OWN CAPSULE and take the NEAREST contact. Not doing this
        // is what makes stairs flutter.
        //
        // The capsule probe selects purely by distance along the sweep, with no walkability test
        // and no notion of a "highest surface in a window": it skips mover-transparent bodies and
        // the ignore set, then takes the minimum distance. Width is the entire mechanism — where two
        // overlapping floors sit slightly apart, a 60-wide footprint stays on the higher one until
        // it has PHYSICALLY left it, so the answer cannot flip frame to frame. A zero-width ray
        // switches on a knife edge, and no hysteresis or tolerance band can fix that because the
        // geometry really is ambiguous under a point.
        //
        // Sweeping down also makes a thin floor's UNDERSIDE unreachable: the top face is simply
        // nearer.
        //
        // The capsule's bottom cap starts at `zTop` and travels to `zBottom`, so the probe covers the
        // same band as the ray it replaces. `capsuleCast` applies mover-transparency and the ignore
        // set.
        if (footRadius > 0.f && bodyHalfH > 0.f) {
            const core::math::Vector3 c0(x, y, zTop + bodyHalfH);
            const core::math::Vector3 c1(x, y, zBottom + bodyHalfH);
            if (const RaycastHit h = phys.capsuleCast(c0, c1, footRadius, bodyHalfH,
                                                      kStaticMask, &ignore);
                h.hit && std::abs(h.normal.z) >= walkableZ
                && h.point.z <= zTop && h.point.z >= zBottom) {
                outZ = h.point.z;
                if (outBody)  *outBody = h.body;
                if (outCount) *outCount = 1;
                if (outNormal) *outNormal = h.normal.z < 0.f
                    ? core::math::Vector3(-h.normal.x, -h.normal.y, -h.normal.z) : h.normal;
                return true;
            }
            // The nearest contact was a wall the capsule is pressed against, or nothing at all. Fall
            // through to the ray, which can see past a flush side contact.
        }

        // The straight probe: `zTop` already bounds it, and every existing caller depends on it
        // accepting a surface anywhere in its window.
        if (searchGround(x, y, 0.f, -1e30f, zTop)) return true;

        // First fallback, unchanged: a ray landing EXACTLY on the shared vertical seam between two
        // adjoining bodies (a staircase built from adjoining boxes, a tiled floor) grazes both
        // bodies' SIDE faces without registering either TOP face — confirmed by inspecting raw hits
        // at x = 240 on a two-box staircase seam. This one is deliberately NOT height-capped: the
        // tread it recovers is a step the character is climbing onto, above the feet by design, and
        // capping it stops the staircase climb dead (measured).
        if (searchGround(x + options.seamNudge, y + options.seamNudge, 0.f, -1e30f, zTop)) return true;

        if (footRadius <= 0.f) return false;        // upward probes opt out: width must not reach up
        // Fallback only: the straight probe can come back empty at a spot where the character is
        // plainly standing on something — on the shared vertical seam between two adjoining bodies
        // (it grazes both side faces and registers neither top face), and, more importantly, over
        // any GAP narrower than the foot: a grate slot, or two meshes that do not quite meet.
        // A zero-width probe can report `walkable=0` for a frame, the mover goes airborne, and
        // depenetration then has to catch it on the very surface the ray had just missed.
        //
        // A downward CAPSULE sweep decides `standing`, and a swept SPHERE for a ground probe covers
        // the footprint width, so mesh seams, grate slots, thin gaps and platform edges never read
        // as airborne.
        //
        // Second fallback, and a swept sphere rather than another offset: no offset of any size
        // helps over a slot, where there is nothing under the probe point at all.
        // The straight probe above stays authoritative for the HEIGHT — a sphere this wide reports
        // contacts up to a radius off to the side, which must not be allowed to perturb the common
        // case — so this runs only once the straight probe has already come back empty.
        //
        // `fallbackMaxZ` (the feet) is what keeps that width honest. A sphere reports contacts up to
        // a radius off to the SIDE, and the highest of those can sit well ABOVE the feet — an 80
        // degree ramp the character is walking into, or the next tread of a staircase. Taken as
        // ground it lifts the body onto geometry it never stood on: unrestricted, this exact change
        // sent the mover climbing the unwalkable ramp and made the staircase bounce again. The
        // fallback exists solely to keep a foot on something that is already underneath, so it may
        // never RAISE the character — only stop it falling into a gap.
        return searchGround(x, y, footRadius,
                            fallbackMaxZ - (options.contactSkin + options.restTolerance),
                            fallbackMaxZ);
    }

    core::math::Vector3 CharacterMover::collideMove(const core::math::Vector3& target) {
        auto& phys = PhysicsWorld::instance();
        if (!phys.ready()) { m_pos = target; return m_pos; }

        m_lastBlocker = INVALID_BODY;
        core::math::Vector3 newPos = m_pos;

        // --- Horizontal: iterative collide-and-slide toward target.xy ---------------------------
        // A single sweep + single slide cannot turn a corner: once the leftover motion after sliding
        // along wall A runs into wall B, a one-pass resolver drops it and the character sticks (that
        // was blocked=1 allowed=0 progress=0 in every corner). Iterating the collide-and-slide until
        // the remaining motion is spent or it stalls avoids that; this is that loop, bounded. Each
        // pass advances up to the first contact, then projects the leftover onto the contact plane so
        // the next pass slides along it.
        //
        // The sweep capsule starts ONE STEP above the feet, so a low step is something the character
        // walks onto rather than into — the ground probe owns that band (with the capsule reaching
        // the floor, a 3 cm mat read as an impassable wall). Steps are resolved with the probe, so
        // the shapes differ here on purpose.
        //
        // That skirt has to SCALE with the capsule, though. A flat stepHeight (40) is a quarter of
        // the standing body (165) but half of the crouched one (80), and once (m_height - bottom)/2
        // falls under the radius the clamp below takes over and the band grows BACK past the body's
        // own top: at 80/r30 the old form swept feet+40..feet+102 for a body only 80 tall, so a
        // crouched player could not fit through an 80-tall opening it visibly clears, and the bottom
        // half of the duck capsule was never swept at all. Capping the skirt at a quarter of the
        // height keeps the standing capsule byte-identical (min(40, 41.25) = 40, halfH 62.5) and
        // gives duck feet+20..feet+80. The clamp's own margin drops to +0.01 for the same reason:
        // radius + 1 would push the crouched band past the head again.
        const core::math::Vector3 horiz0(target.x - m_pos.x, target.y - m_pos.y, 0.f);
        const float horizLen = std::sqrt(horiz0.x * horiz0.x + horiz0.y * horiz0.y);
        if (horizLen > 1e-4f) {
            const float bottom = std::min(m_options.stepHeight, m_height * 0.25f);
            const float halfH  = std::max((m_height - bottom) * 0.5f, m_radius + 0.01f);
            core::math::Vector3 remaining = horiz0;
            // Lateral-drift guard: sliding is allowed to redirect the walk, but not to carry the
            // body sideways past maxLateralDrift of where it was asked to go: chained slides around
            // a corner or a wedge can walk the character off along a wall it merely brushed. `dir0`
            // is the direction actually requested this frame; `lastResolved` is the fallback.
            const core::math::Vector3 slideStart = newPos;
            const float d0x = horiz0.x / horizLen, d0y = horiz0.y / horizLen;
            const float maxDriftSq = m_options.maxLateralDrift * m_options.maxLateralDrift;
            core::math::Vector3 lastResolved = newPos;
            // PER-PASS IGNORE SET: add every body hit to the mover's ignore set for this move, and
            // clear it around each sweep-move. Without it a slide can spend every remaining pass
            // re-hitting the body it has already resolved against and make no progress at all.
            // Seeded with the mover's permanent set so one list serves both.
            std::vector<BodyId> slideIgnore = m_ignoredBodies;
            // Every contact plane met during this move, kept so the leftover can be made to satisfy
            // ALL of them at once rather than only the most recent — see the relaxation below.
            std::vector<core::math::Vector3> planes;
            for (int iter = 0; iter < m_options.slideIterations; ++iter) {
                const float len = std::sqrt(remaining.x * remaining.x + remaining.y * remaining.y);
                if (len <= 1e-3f) break;
                // Sweep ALONG THE GROUND PLANE, not flat. A flat sweep drives straight into an
                // up-slope, so sweepBody clamps the move and the character only climbs by bumping
                // and letting the step-up probe lift it — which is why the achieved speed measured
                // 131 vs 455 on alternate frames in game (ramp of 39 degrees). Projecting the flat
                // direction onto the plane makes the sweep parallel to the surface, so the surface
                // cannot block it. The along-ground delta's z comes from the stored ground normal.
                core::math::Vector3 dir = remaining * (1.f / len);
                float pathLen = len;
                if (m_grounded) {
                    const core::math::Vector3& n = m_groundNormal;
                    const float d = dir.x * n.x + dir.y * n.y + dir.z * n.z;
                    core::math::Vector3 p(dir.x - n.x * d, dir.y - n.y * d, dir.z - n.z * d);
                    const float pl = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
                    if (pl > 1e-3f) {
                        p = p * (1.f / pl);
                        // How much of a unit step along the plane is horizontal. Near-vertical means
                        // the "plane" is a wall we happen to be standing against — walking along it
                        // is not a walk, so leave those to the flat sweep and its slide.
                        const float horiz = std::sqrt(p.x * p.x + p.y * p.y);
                        if (horiz > 0.3f) {
                            dir = p;
                            pathLen = len / horiz;   // travel far enough to cover `len` horizontally
                        }
                    }
                }
                const core::math::Vector3 centre = newPos + core::math::Vector3(0, 0, bottom + halfH);
                float allowed = pathLen;
                core::math::Vector3 hitNormal;
                BodyId contactBody = INVALID_BODY;
                const bool blocked = sweepBody(phys, centre, dir, pathLen, m_radius, halfH,
                                               walkableNormalZ(), allowed,
                                               hitNormal, slideIgnore, m_options, &contactBody);
                // Report the FIRST thing that stopped the move (moverDebugLogBlocker reads this), not
                // whatever the last slide pass grazed.
                if (blocked && m_lastBlocker == INVALID_BODY) m_lastBlocker = contactBody;
                // Advance up to the contact (the whole way when nothing blocked). z moves too now:
                // on a slope `dir` carries the climb, and the ground resolve below refines it rather
                // than recreating it from scratch.
                newPos.x += dir.x * allowed;
                newPos.y += dir.y * allowed;
                newPos.z += dir.z * allowed;

                // Did this pass carry us too far off the requested line? Measure the component of
                // the whole slide PERPENDICULAR to the requested direction, and if it exceeds
                // maxLateralDrift, give up on the rest of the slide and keep the last position that
                // was within bounds. Checked after the advance so the offending pass is the one
                // undone.
                const float dx = newPos.x - slideStart.x, dy = newPos.y - slideStart.y;
                const float along = dx * d0x + dy * d0y;
                const float px = dx - d0x * along, py = dy - d0y * along;
                if (px * px + py * py > maxDriftSq) { newPos = lastResolved; break; }
                lastResolved = newPos;

                if (!blocked) break;
                remaining.x -= dir.x * allowed;
                remaining.y -= dir.y * allowed;
                // Project the leftover onto the blocking plane (drop the into-surface component) so the
                // next pass slides along the wall. Normalize the normal AFTER dropping Z, or the
                // removal is only partial and the body seeps through. A near-vertical normal (a stair
                // nose / ledge caught in the sweep band) has no horizontal direction to slide along —
                // stop rather than smear the move along the geometry.
                if (contactBody != INVALID_BODY) slideIgnore.push_back(contactBody);

                // The VELOCITY loses its into-surface component too, not just the leftover delta:
                // `d = dot(vel, n); if (d < 0) d = -d*restitution;
                // vel = vel - n*dot + n*d`. With restitution 0 that reduces to dropping the
                // into-surface part. Leaving it in is why a character pressed against a wall kept a
                // velocity pointing into it.
                {
                    const float vd = m_velocity.x * hitNormal.x + m_velocity.y * hitNormal.y
                                   + m_velocity.z * hitNormal.z;
                    if (vd < 0.f) {
                        // vel = vel - n*dot + n*(-dot * sqrtRestitution). At 0 that is a plain drop
                        // of the into-surface part; above 0 the surface pushes back.
                        const float refl = -vd * m_restitutionSqrt;
                        m_velocity.x += hitNormal.x * (refl - vd);
                        m_velocity.y += hitNormal.y * (refl - vd);
                        m_velocity.z += hitNormal.z * (refl - vd);
                    }
                }

                float nx = hitNormal.x, ny = hitNormal.y;
                const float nl = std::sqrt(nx * nx + ny * ny);
                if (nl <= 1e-3f) break;
                nx /= nl; ny /= nl;
                // The leftover delta gets the same treatment as the velocity: drop the into-surface
                // part, then add it back reflected and scaled by sqrt(restitution).
                const float into = remaining.x * nx + remaining.y * ny;
                const float bounce = into < 0.f ? -into * m_restitutionSqrt : 0.f;
                remaining.x += nx * (bounce - into);
                remaining.y += ny * (bounce - into);

                // MULTI-PLANE RELAXATION: accumulate every plane met during the move and project the
                // leftover against ALL of them, up to five times, until no plane is being entered:
                //
                //     do { changed = 0;
                //          for each plane p: d = dot(delta, p);
                //              if (d < 1e-4) { changed = 1; delta += p * -d; } }
                //     while (changed && --tries);
                //
                // Projecting onto only the newest plane — what the line above does on its own, and
                // what we did exclusively — lets pass 2 undo the constraint pass 1 established, so a
                // corner or a wedge can walk the body back into a wall it had already resolved
                // against. Relaxing against the whole set is what makes corners behave.
                //
                // We keep the planes HORIZONTAL: the horizontal sweep's band starts a step above the
                // feet, and a walkable contact there is a step nose the loop breaks on anyway (see
                // the nl test above).
                planes.push_back(core::math::Vector3(nx, ny, 0.f));
                for (int relax = 0; relax < 5; ++relax) {
                    bool changed = false;
                    for (const auto& pl : planes) {
                        const float d = remaining.x * pl.x + remaining.y * pl.y;
                        if (d < 1e-4f) {
                            changed = true;
                            remaining.x -= pl.x * d;
                            remaining.y -= pl.y * d;
                        }
                    }
                    if (!changed) break;
                }
                // Reversed relative to what was asked for: stop rather than walk backwards.
                if (remaining.x * horiz0.x + remaining.y * horiz0.y <= 0.f) break;
            }
        }

        // --- Step up/down: follow the floor, but ONLY while standing ----------------------------
        // The walking path must not own the vertical axis. It used to snap to the highest floor
        // within 200 below unconditionally, which meant a jump was cancelled the instant a caller
        // set the next walk position — the impulse went in and the character never left the ground.
        // Step assist is gated the same way: raise the target z by the step bias only when the
        // penetration pass reports `standing`. Airborne z belongs to update().
        // Probe around the z the along-ground sweep just produced, NOT around the old one. On a
        // slope the sweep has already carried the body up (or down) the face, and re-probing from
        // the previous height would look for ground the climb has left behind — the old flat-sweep
        // design could only afford that because it never moved z here at all.
        // Stage z snapshots for resolveStagesDebug (PETROL_MOVER_DEBUG). Cheap and unconditional:
        // four floats and an int, so the traced and untraced builds stay the same code path.
        const float dbgZ0 = m_pos.z;
        const float dbgZSweep = newPos.z;
        int dbgFlags = 0;
        BodyId dbgBody = INVALID_BODY;
        int   dbgCount = 0;
        float dbgSecondZ = 0.f;

        if (m_grounded && m_velocity.z <= 0.f) {
            float groundZ = 0.f;
            if (findGround(phys, newPos.x, newPos.y,
                           newPos.z + m_options.restTolerance, newPos.z - m_options.magnetizeDrop, groundZ,
                           walkableNormalZ(), m_ignoredBodies, m_radius, newPos.z, m_height * 0.5f,
                           m_options, &m_groundNormal, &m_groundBody,
                           moverDebugOn() ? &dbgCount : nullptr,
                           moverDebugOn() ? &dbgSecondZ : nullptr)) {
                newPos.z = restOn(groundZ);
                m_velocity.z = 0.f;
                dbgBody = m_groundBody;
                dbgFlags |= 1;
            } else {
                m_groundBody = INVALID_BODY;
                // Walked off a ledge: no floor within one step. Hand over to gravity.
                m_grounded = false;
            }
        }

        // STEP-UP. Climbing is not something the floor probe does by reaching upward — it is an
        // explicit lift, and only for a body that was actually resting on something (m_grounded here
        // still holds the previous frame's depenetration result — this frame's hasn't run yet, which
        // is fine: "was I standing a moment ago" is the intended gate). This runs BEFORE
        // depenetration on purpose: the horizontal sweep clears a low step because its band starts a
        // full step above the feet (see above), but the full-height depenetration capsule genuinely
        // overlaps that step's face — its true minimum-separation push is a shallow diagonal (mostly
        // horizontal) that shoves the walk right back out before it ever reaches the tread. Raising z
        // here, ahead of depenetration, means depenetration then runs against a capsule that already
        // clears the step and has nothing horizontal left to push against.
        const float dbgZProbe = newPos.z;

        if (m_grounded && m_velocity.z <= 0.f && horizLen > 1e-4f) {
            // A straight-down ray at the capsule's own centre cannot see a step until the centre is
            // already inside the step's footprint — but the centre can never get there on its own:
            // the capsule's leading surface (one radius ahead of centre) touches the riser first, and
            // depenetration would hold the centre back there, one radius short, forever.
            //
            // Detect the riser the way depenetration itself would — by actually overlapping the full
            // body capsule where the walk landed — rather than a forward ray reaching a fixed
            // distance ahead. A fixed-distance ray finds the NEXT riser too, the moment the capsule is
            // more than a tread-depth's remainder past the one it just climbed (these treads are
            // shallower than the capsule is wide). An overlap only exists when the capsule is
            // genuinely touching something, which is exactly "blocked right now" — it says nothing
            // about geometry further ahead, so it cannot fire early for a step not yet reached.
            const core::math::Vector3 dir(horiz0.x / horizLen, horiz0.y / horizLen, 0.f);
            const float bodyHalfH = m_height * 0.5f;
            const core::math::Vector3 bodyCentre = newPos + core::math::Vector3(0, 0, bodyHalfH);
            core::math::Vector3 probeAt = newPos;
            bool haveWall = false;
            for (const auto& c : phys.overlapCapsule(bodyCentre, m_radius, bodyHalfH,
                                                      kStaticMask, &m_ignoredBodies)) {
                // A wall dead ahead, not underfoot or to the side: pushing back the way we are
                // walking (into it). A flat floor/ceiling contact has ~zero horizontal component and
                // fails this on its own, so there is no need to test the normal's steepness here —
                // the corner of a riser reports a normal blended enough to pass depenetrate's own
                // walkable test, and this is exactly the contact that needs to be treated as a riser.
                const float into = -(dir.x * c.normal.x + dir.y * c.normal.y);
                if (into < 0.3f || c.depth <= 0.5f) continue;
                // The capsule's leading surface has penetrated `depth` past the riser's face; the
                // face itself sits that far back from the leading edge (centre + radius, along the
                // direction of travel), plus a hair further to land past it rather than on the seam.
                probeAt.x = newPos.x + dir.x * (m_radius - c.depth + 0.5f);
                probeAt.y = newPos.y + dir.y * (m_radius - c.depth + 0.5f);
                haveWall = true;
                break;
            }
            float stepZ = 0.f;
            if (haveWall
                && findGround(phys, probeAt.x, probeAt.y,
                              newPos.z + m_options.stepHeight, newPos.z + m_options.restTolerance,
                              stepZ, walkableNormalZ(), m_ignoredBodies, 0.f, 0.f, 0.f, m_options)
                && restOn(stepZ) > newPos.z && restOn(stepZ) - newPos.z <= m_options.stepHeight) {
                // Only if the raised capsule actually fits — a step under a low soffit is not a
                // step. A capsule resting on a surface reports zero-depth contacts, which are not a
                // reason to refuse the climb, so only genuine burial counts (using the contact skin
                // rather than depenetrate's tighter resting threshold).
                const float halfH = m_height * 0.5f;
                // Test the fit where the body would actually END UP — at the tread's REST height,
                // not flush on it. Testing flush understates the clearance by contactSkin and would
                // refuse a step that genuinely fits.
                const core::math::Vector3 raisedCentre(newPos.x, newPos.y, restOn(stepZ) + halfH);
                bool buried = false;
                for (const auto& c : phys.overlapCapsule(raisedCentre, m_radius, halfH,
                                                         kStaticMask, &m_ignoredBodies))
                    if (c.depth > m_options.contactSkin) { buried = true; break; }
                if (!buried) {
                    newPos.z = restOn(stepZ);
                    m_velocity.z = 0.f;
                    dbgFlags |= 2;
                }
            }
        }

        const float dbgZStep = newPos.z;

        // --- Depenetration: leave no frame ending inside geometry --------------------------------
        // The sweep alone cannot recover from a body that is already overlapping (spawned inside a
        // prop, carried into a wall by a moving surface, squeezed in a corner). Push out every
        // frame in this pass. A contact facing up also counts as standing, which is how `standing`
        // is decided in the first place.
        // A rising body still overlaps the floor it just left, and that contact faces up — taking it
        // as "standing" re-grounded the character on the first frame of every jump. Only a body that
        // is not on its way up may be grounded by an overlap.
        core::math::Vector3 groundNormal;
        if (depenetrate(phys, newPos, 0.f, m_radius, m_height * 0.5f, walkableNormalZ(),
                        groundNormal, m_ignoredBodies, newPos - m_pos,
                        m_grounded, m_groundNormal, m_options)
            && m_velocity.z <= 0.f) {
            m_grounded = true;
            if (m_velocity.z < 0.f) m_velocity.z = 0.f;
            dbgFlags |= 4;
        }

        // Last-ditch recovery: if the feet ended up UNDER a floor (a bad step, a seam between
        // meshes), the normal probe cannot see it — it only looks from feet+step downwards. Look
        // a short way up and climb back onto the first walkable surface found.
        //
        // An UPWARD findGround is a dangerous instrument and needs both guards below. It accepts a
        // surface by abs(normal.z) >= walkableZ (sign-agnostic, for inverted mesh normals), so the
        // UNDERSIDE of a ceiling — and the TOP face of a slab the capsule straddles — qualify as
        // "ground" just as readily as a floor does, and it takes the HIGHEST such hit. The gate
        // "!grounded && v.z <= 0" below is necessary but nowhere near sufficient on its own: it
        // reads like it excludes the dangerous case but excludes
        // only the ASCENT: every descent, and the whole falling half of every jump arc, satisfies
        // v.z <= 0 while the head is nearest to whatever is overhead. Both other probes are
        // bounded at feet + restTolerance for exactly this defect; this one was missed.
        //
        //  1. Fire only on GENUINE BURIAL — the condition the paragraph above actually describes,
        //     and an observable one: overlap the capsule where it stands and require a contact
        //     deeper than contactSkin (default 1.1). That is the same "more than a resting contact
        //     skin" threshold the step-up's fit test uses; minDepenetrationDepth (default 0.5) is
        //     deliberately NOT the one to reuse — it is the threshold for nudging a body, which
        //     must react to shallower contact than a teleport may. A body merely brushing geometry
        //     is not stuck.
        //  2. Bound the window at feet + stepHeight rather than feet + m_height. A window as tall
        //     as the body can reach ceiling-height geometry; a window one step tall can only reach
        //     the floor the feet fell through, which is the whole point of the block.
        if (!m_grounded && m_velocity.z <= 0.f) {
            const float halfH = m_height * 0.5f;
            const core::math::Vector3 centre = newPos + core::math::Vector3(0, 0, halfH);
            bool buried = false;
            for (const auto& c : phys.overlapCapsule(centre, m_radius, halfH,
                                                     kStaticMask, &m_ignoredBodies))
                if (c.depth > m_options.contactSkin) { buried = true; break; }

            if (float above = 0.f; buried
                && findGround(phys, newPos.x, newPos.y,
                              newPos.z + m_options.stepHeight, newPos.z, above,
                              walkableNormalZ(), m_ignoredBodies, 0.f, 0.f, 0.f, m_options)) {
                newPos.z = restOn(above);
                m_grounded = true;
                m_velocity.z = 0.f;
                dbgFlags |= 8;
            }
        }

        // PUSH DYNAMIC BODIES. The mover's own queries deliberately exclude the
        // Moving layer, which is where pushable props end up — that is what keeps the character
        // from snagging on a ragdoll. Pushing is therefore a SEPARATE query against that layer:
        // we are not blocked by these bodies, we shove them.
        //
        // Only genuinely Dynamic bodies are pushed. The Moving layer also holds mover-transparent
        // Static and Kinematic bodies, and shoving a wall is not a thing.
        if (m_pushForce > 0.f && m_mass > 0.f && horizLen > 1e-4f) {
            constexpr uint32_t kMovingMask = 1u << 1;
            const float halfH = m_height * 0.5f;
            const core::math::Vector3 centre = newPos + core::math::Vector3(0, 0, halfH);
            const core::math::Vector3 dir(horiz0.x / horizLen, horiz0.y / horizLen, 0.f);
            for (const auto& c : phys.overlapCapsule(centre, m_radius, halfH,
                                                     kMovingMask, &m_ignoredBodies)) {
                if (phys.getBodyMotionType(c.body) != MotionType::Dynamic) continue;
                // And the body must ACCEPT mover force: being dynamic is not on its own permission
                // to be shoved.
                if (!phys.bodyTakesMoverForce(c.body)) continue;
                // The push formula, in two halves.
                //
                // Form the scalar `mover_mass * push_force`; combine it with the TARGET's mass as a
                // HARMONIC MEAN and scale the velocity by that:
                //
                //     f = 2*a*m / (m + a),   a = mover_mass * push_force,   m = target mass
                //     impulse = velocity * f
                //
                // The harmonic mean is what makes this behave: for a light prop f -> 2m (it gets
                // flung), for a heavy one f -> 2a (a fixed, small nudge no matter how heavy). Without
                // it a crate would either be immovable or launched depending only on its mass.
                //
                // We work directly in the world's configured units with masses in kg, so no unit
                // conversion factor is applied here.
                //
                // The velocity is the one the mover actually ACHIEVED — built as
                // (target - pos)/dt, which is exactly sampledVelocity.
                const float a = m_mass * m_pushForce;
                const float mb = phys.getBodyMass(c.body);
                if (mb <= 0.f) continue;
                const float f = (2.f * a * mb) / (mb + a);
                phys.addBodyImpulse(c.body, {m_sampledVel.x * f, m_sampledVel.y * f, 0.f});
            }
        }

        // Airborne means no support, on every path out of here. Scattering this into each branch
        // that clears `grounded` is how a stale standing_body survives one of them.
        if (!m_grounded) m_groundBody = INVALID_BODY;

        m_pos = newPos;
        resolveStagesDebug(dbgZ0, dbgZSweep, dbgZProbe, dbgZStep, dbgFlags,
                           dbgBody, dbgCount, dbgSecondZ);
        return m_pos;
    }

    void CharacterMover::update(float dt) {
        if (dt <= 0.f) return;

        // Velocity integration — two rules, chosen by whether the mover is standing, both built on
        // expf.
        //
        //   airborne: vel = exp(-damping*dt) * vel + dt*gravity
        //   standing: vel = (vel - standingPull) * exp(-damp_standing*dt) + standingPull
        //
        // standingPull defaults to (0, 0, -100): a standing body's velocity decays toward a gentle
        // downward pull rather than toward zero, which keeps it against the floor. With both damping
        // values at 0 each exponential is 1 and this reduces to the plain Euler step, so nothing
        // changes for movers that do not ask for damping.
        //
        // This runs BEFORE the ready() check: only the ground query needs a physics world, and
        // leaving gravity behind that check means a jump with no level loaded rises forever.
        const core::math::Vector3& standingPull = m_options.standingPull;
        if (m_grounded) {
            const float k = std::exp(-m_dampStanding * dt);
            m_velocity.x = (m_velocity.x - standingPull.x) * k + standingPull.x;
            m_velocity.y = (m_velocity.y - standingPull.y) * k + standingPull.y;
            m_velocity.z = (m_velocity.z - standingPull.z) * k + standingPull.z;
        } else {
            const float k = std::exp(-m_damping * dt);
            m_velocity.x = m_velocity.x * k + m_gravity.x * dt;
            m_velocity.y = m_velocity.y * k + m_gravity.y * dt;
            m_velocity.z = m_velocity.z * k + m_gravity.z * dt;
        }
        const float targetZ = m_pos.z + m_velocity.z * dt;

        auto& phys = PhysicsWorld::instance();
        if (!phys.ready()) {
            m_pos.z = targetZ;
        } else {
            if (m_velocity.z > 0.f) {
                // Rising: nothing underneath can stop us, and probing for it is what used to eat the
                // jump. What CAN stop us is a ceiling — sweep the capsule upward over the distance
                // this frame would cover and clamp to the first contact. A head bump is a stop, not
                // a bounce: the velocity is zeroed and gravity takes it from there.
                const float rise = m_velocity.z * dt;
                const float halfH = m_height * 0.5f;
                const core::math::Vector3 centre = m_pos + core::math::Vector3(0, 0, halfH);
                float allowed = rise;
                core::math::Vector3 hitNormal;  // required by sweepBody's signature; a head bump
                                                 // always just stops, so the normal goes unread here
                BodyId ceilBody = INVALID_BODY;
                if (sweepBody(phys, centre, {0.f, 0.f, 1.f}, rise, m_radius, halfH,
                              walkableNormalZ(), allowed, hitNormal, m_ignoredBodies,
                              m_options, &ceilBody)) {
                    m_pos.z += std::min(allowed, rise);
                    m_velocity.z = 0.f;
                    jumpClampDebug(phys, rise, allowed, ceilBody, hitNormal);
                } else {
                    m_pos.z = targetZ;
                }
                m_grounded = false;
            } else {
                float groundZ = 0.f;
                // MAGNETIZE: while already standing, stick to walkable ground within a step of the feet
                // even though gravity's targetZ has dipped below it. Walking down stairs, each tread
                // sits just under targetZ; the old land test (groundZ >= targetZ) then failed, grounded
                // dropped, and — because collideMove's step-z is gated on grounded — the next frame the
                // mover free-fell to the lower step and bounced. Keep `standing` and snap down; this is
                // that snap. Only a drop of more than one step (a real ledge) hands off to gravity.
                // (A run off the stairs still leaves the ground because the horizontal carry clears the
                // step within a frame.)
                if (m_grounded && findGround(phys, m_pos.x, m_pos.y, m_pos.z + m_options.restTolerance,
                                             m_pos.z - m_options.magnetizeDrop, groundZ,
                                             walkableNormalZ(), m_ignoredBodies, m_radius, m_pos.z,
                                             m_height * 0.5f, m_options, &m_groundNormal, &m_groundBody)) {
                    m_pos.z = restOn(groundZ);
                    m_grounded = true;
                    m_velocity.z = 0.f;
                } else if (findGround(phys, m_pos.x, m_pos.y, m_pos.z + m_options.restTolerance,
                                      targetZ - m_options.landingProbeBelow,
                                      groundZ, walkableNormalZ(), m_ignoredBodies, m_radius, m_pos.z,
                                      m_height * 0.5f, m_options, &m_groundNormal, &m_groundBody)
                           && restOn(groundZ) >= targetZ) {
                    // Airborne: catch the floor we would pass through this frame (a landing). The
                    // test is against the REST height, not the surface: falling to within the skin
                    // of a floor is already a landing, and comparing flush would let one more frame
                    // of gravity carry the feet below it first.
                    m_pos.z = restOn(groundZ);
                    m_grounded = true;
                    m_velocity.z = 0.f;
                } else {
                    m_pos.z = targetZ;
                    m_grounded = false;
                    // Going airborne forgets the plane AND the support. A stale normal would keep
                    // redirecting the walk along a surface that is no longer underfoot, and a stale
                    // standing_body would name a floor we have left.
                    m_groundNormal = {0.f, 0.f, 1.f};
                    m_groundBody = INVALID_BODY;
                }
            }
        }

        if (!m_grounded) m_groundBody = INVALID_BODY;

        // MOVING PLATFORM CARRY: take the standing body's TRANSFORM DELTA. A keyframed platform is
        // animated by being placed, not by being given a velocity, so its reported velocity can be
        // zero while it is plainly moving — the transform is the ground truth either way, and it
        // covers both drive styles.
        //
        // Only carried when the support is the SAME body as last frame. Stepping from one platform to
        // another, or onto one from static ground, must not apply the difference between two unrelated
        // transforms as motion.
        //
        // Gated on the support DECLARING that it carries (the standing-velocity flag). Without the
        // gate a body that moves but is not meant to carry — a swinging door leaf, a lift shaft wall
        // — would drag the player along with it.
        m_surfaceVel = {0.f, 0.f, 0.f};
        if (m_grounded && m_groundBody != INVALID_BODY && phys.ready()
            && phys.bodyGivesStandingVelocity(m_groundBody)) {
            core::math::Vector3 bp;
            core::math::Quaternion br;
            phys.getBodyTransform(m_groundBody, bp, br);
            if (m_groundBody == m_carryBody) {
                // Translation of the support.
                core::math::Vector3 carry(bp.x - m_carryPos.x,
                                          bp.y - m_carryPos.y,
                                          bp.z - m_carryPos.z);

                // Plus the part of its ROTATION that moves our footprint — but ONLY when the support
                // genuinely rotated. `offset` is measured from the BODY ORIGIN, and a level mesh is
                // created at {0,0,0}, so a character standing a few thousand units away has a lever
                // arm that long. Multiplying float noise in a near-identity quaternion by that arm
                // threw the player across the map: this is the "hands fly away while aiming"
                // regression, and it is why the identity test below is not an optimisation.
                //
                // A unit quaternion's w is +-1 exactly when the rotation is identity; the threshold
                // is a hair off 1 so that only real rotation gets through.
                const core::math::Quaternion dq = br * m_carryRot.inverse();
                if (std::fabs(dq.w) < 0.9999995f) {
                    const core::math::Vector3 offset = m_pos - m_carryPos;
                    const core::math::Vector3 swung = dq.rotate(offset);
                    carry.x += swung.x - offset.x;
                    carry.y += swung.y - offset.y;
                    carry.z += swung.z - offset.z;
                }

                m_pos = m_pos + carry;
                m_surfaceVel = carry * (1.f / dt);
            }
            m_carryBody = m_groundBody;
            m_carryPos  = bp;
            m_carryRot  = br;
        } else {
            m_carryBody = INVALID_BODY;
        }

        // What the body ACHIEVED over the whole frame — the walk that collideMove applied plus the
        // vertical step just taken. Callers read this next frame through sampledVelocity() and
        // accelerate from it; see the notes in the header.
        m_sampledVel = (m_pos - m_prevSample) * (1.f / dt);
        m_prevSample = m_pos;

        // Rise bookkeeping: stamp the origin the frame the feet leave the
        // ground, then accumulate. Grounded, both are dead — a rise that has landed is over, and
        // leaving the origin behind would make riseTime read as the time since the LAST jump rather
        // than the current one.
        if (m_grounded) {
            m_riseTime = 0.f;
        } else {
            if (m_wasGrounded) { m_riseOrigin = m_pos; m_riseTime = 0.f; }
            m_riseTime += dt;
        }
        m_wasGrounded = m_grounded;
        moverGroundDebug(phys);
        groundedFlipDebug();
        slopeMotionDebug(dt);
    }

    // PETROL_MOVER_DEBUG: per-frame vertical motion WHILE GROUNDED. Silent on flat ground by
    // construction, so anything it prints is the character changing height while standing — stairs
    // and ramps, and nothing else. This is the measurement the stairs report still lacks: the owner
    // sees camera shake and cannot run there, while [gndflip] proves `grounded` is rock steady and
    // [gndray] proves in_air never rises. So the remaining suspect is the SHAPE of the vertical
    // motion, not its stability.
    // What to look for. The along-ground move is redistributed so the capsule travels ALONG the
    // ground plane in one sweep (the horizontal delta's z comes from the stored ground normal and is
    // subtracted from the vertical delta). We move flat and then snap z afterwards, so on a slope dz
    // should arrive as a SAWTOOTH — a flat frame, then a catch-up jump — rather than a steady dz
    // proportional to speed. `sampledXY` is printed alongside because callers rebuild their planar
    // velocity from it every frame, and run speed is derived from that; if it collapses here,
    // "cannot run on stairs" follows directly.
    void CharacterMover::slopeMotionDebug(float dt) const {
        static const bool on = std::getenv("PETROL_MOVER_DEBUG") != nullptr;
        if (!on) return;
        static float lastZ = 0.f;
        static bool  have  = false;
        const float dz = have ? m_pos.z - lastZ : 0.f;
        lastZ = m_pos.z;
        const bool first = !have;
        have = true;
        if (first || !m_grounded || std::abs(dz) < 0.01f) return;
        static unsigned n = 0;
        if (++n > 240 && n % 50 != 0) return;
        const float sxy = std::sqrt(m_sampledVel.x * m_sampledVel.x + m_sampledVel.y * m_sampledVel.y);
        std::printf("[gndz] #%u z=%.2f dz=%+.2f (dz/dt=%+.0f) vel.z=%.1f sampledXY=%.0f dt=%.4f\n",
                    n, m_pos.z, dz, dz / dt, m_velocity.z, sxy, dt);
    }

    // PETROL_MOVER_DEBUG: the four stages of collideMove that can each move z, printed on the frames
    // where z REVERSES direction plus the two frames either side for context. Three fixtures built to
    // the measured shape of the in-game bounce (convex two-body ramp foot, single-body inverted-mesh
    // ramp foot with a shared edge, staircase) all climbed monotonically, which means the shape alone
    // does not identify the stage responsible — so stop guessing at geometry and name the stage.
    //
    // Read it as: whichever pair of adjacent z values differs on the up frame, and differs the other
    // way on the down frame, is the stage doing it. `flags` says which stages actually fired, which
    // separates "this stage moved z" from "this stage ran and chose not to".
    void CharacterMover::resolveStagesDebug(float z0, float zSweep, float zProbe, float zStep,
                                            int flags, BodyId body, int count, float secondZ) const {
        if (!moverDebugOn()) return;
        // Ring of the last few frames, so the two frames BEFORE a reversal can be printed too — the
        // stage that sets up a bounce runs before the frame the bounce is visible on.
        struct Frame {
            float z0, zSweep, zProbe, zStep, zFinal; int flags;
            BodyId body; int count; float secondZ;
        };
        static Frame ring[3] = {};
        static int   have = 0, lastDir = 0, printed = 0;
        static unsigned n = 0;
        ++n;
        ring[0] = ring[1]; ring[1] = ring[2];
        ring[2] = Frame{z0, zSweep, zProbe, zStep, m_pos.z, flags, body, count, secondZ};
        if (have < 3) { ++have; return; }

        const float dz = m_pos.z - z0;
        if (!m_grounded || std::fabs(dz) < 0.01f) return;
        const int dir = dz > 0.f ? 1 : -1;
        const bool reversal = lastDir != 0 && dir != lastDir;
        lastDir = dir;
        if (!reversal || ++printed > 12) return;

        std::printf("[stages] reversal #%d at frame %u\n", printed, n);
        for (const Frame& f : ring)
            std::printf("         z0=%8.2f -> sweep=%8.2f -> probe=%8.2f -> step=%8.2f -> "
                        "final=%8.2f  [%s%s%s%s] gnd body=%u walkable=%d 2nd=%.2f\n",
                        f.z0, f.zSweep, f.zProbe, f.zStep, f.zFinal,
                        (f.flags & 1) ? "probe " : "", (f.flags & 2) ? "STEP " : "",
                        (f.flags & 4) ? "depen " : "", (f.flags & 8) ? "BURIAL" : "",
                        f.body, f.count, f.secondZ);
    }

    // PETROL_MOVER_DEBUG: every clamp of a RISE. This is the suspected spawn mechanism — the branch
    // zeroes m_velocity.z on ANY upward contact, so a ceiling caught on the very first frame of a
    // jump annihilates the impulse and the player never leaves the floor, which is exactly
    // "no jump only here, and here has a ceiling". `clearance` is the honest measurement the
    // hypothesis needs: the real headroom above the feet, cast far enough to also come back empty.
    void CharacterMover::jumpClampDebug(PhysicsWorld& phys, float rise, float allowed,
                                        BodyId body, const core::math::Vector3& n) const {
        static const bool on = std::getenv("PETROL_MOVER_DEBUG") != nullptr;
        if (!on) return;
        const float halfH = m_height * 0.5f;
        const core::math::Vector3 centre = m_pos + core::math::Vector3(0, 0, halfH);
        float clearance = -1.f;
        if (const RaycastHit h = phys.capsuleCast(centre, centre + core::math::Vector3(0, 0, 400.f),
                                                  m_radius, halfH, kStaticMask, &m_ignoredBodies);
            h.hit)
            clearance = h.point.z - m_pos.z;
        std::printf("[jumpclamp] feet.z=%.1f h=%.1f rise=%.2f allowed=%.2f body=%u n.z=%.3f "
                    "headroom=%.1f (need > %.1f to keep the jump)\n",
                    m_pos.z, m_height, rise, allowed, body, n.z, clearance,
                    m_height + m_options.ignoreBelow);
    }

    // PETROL_MOVER_DEBUG: print only when `grounded` CHANGES. Silent on flat ground, so a stream of
    // these IS the stairs symptom: a flapping grounded flips the script layer's ground ray, and
    // every flip to airborne re-drives the unit — which would show up exactly as "camera shakes on
    // stairs" and "cannot run on stairs".
    void CharacterMover::groundedFlipDebug() const {
        static const bool on = std::getenv("PETROL_MOVER_DEBUG") != nullptr;
        if (!on) return;
        static int last = -1;
        const int now = m_grounded ? 1 : 0;
        if (now == last) return;
        last = now;
        std::printf("[gndflip] grounded %d -> %d at z=%.2f vel.z=%.2f\n",
                    now ^ 1, now, m_pos.z, m_velocity.z);
    }

    // PETROL_MOVER_DEBUG diagnostic: what is actually holding the character up.
    // The [gndray] probes established that the world floor sits ~50 BELOW the feet while the mover
    // keeps reporting ground, so the mover and script layer disagree about where the ground is. The
    // two candidate explanations differ only in the query, so ask both here side by side:
    //   staticMask — exactly what findGround uses (layer 0 only)
    //   allLayers  — the same segment unfiltered, i.e. what a script raycast sees
    // A body present in the second and absent from the first means the level's collision is NOT on
    // layer 0 and kStaticMask is the bug; a mover reporting grounded with NEITHER finding anything
    // under the feet means the support comes from depenetrate's lateral overlap, not from a floor.
    void CharacterMover::moverGroundDebug(PhysicsWorld& phys) const {
        static const bool on = std::getenv("PETROL_MOVER_DEBUG") != nullptr;
        if (!on) return;
        static unsigned n = 0;
        // Every 120th, not 300th: the last run produced only the 5 early samples because the level
        // ran ~200 frames after the mover appeared, which left the drift itself unobserved.
        if (++n > 5 && n % 120 != 0) return;
        std::printf("[movergnd] #%u pos(%.1f,%.1f,%.1f) grounded=%d vel.z=%.2f r=%.1f h=%.1f\n",
                    n, m_pos.x, m_pos.y, m_pos.z, m_grounded ? 1 : 0, m_velocity.z,
                    m_radius, m_height);
        const core::math::Vector3 top{m_pos.x, m_pos.y, m_pos.z + m_options.stepHeight};
        const core::math::Vector3 bot{m_pos.x, m_pos.y, m_pos.z - 500.f};
        const auto dump = [&](const char* tag, const std::vector<RaycastHit>& hs) {
            std::printf("   [%s] %zu hit(s)\n", tag, hs.size());
            for (const auto& h : hs)
                std::printf("      body %u z=%.1f n.z=%.3f (drop %.1f below feet)\n",
                            h.body, h.point.z, h.normal.z, m_pos.z - h.point.z);
        };
        dump("staticMask", phys.raycastAll(top, bot, kStaticMask, &m_ignoredBodies));
        dump("allLayers",  phys.raycastAll(top, bot, 0xFFFFFFFFu, &m_ignoredBodies));
        // What depenetrate would see standing here — the lateral-support hypothesis.
        const float halfH = m_height * 0.5f;
        const auto contacts = phys.overlapCapsule(m_pos + core::math::Vector3(0, 0, halfH),
                                                  m_radius, halfH, kStaticMask, &m_ignoredBodies);
        std::printf("   [overlap] %zu contact(s)\n", contacts.size());
        for (const auto& c : contacts)
            std::printf("      body %u n(%.2f,%.2f,%.2f) depth=%.2f\n",
                        c.body, c.normal.x, c.normal.y, c.normal.z, c.depth);
    }
}
