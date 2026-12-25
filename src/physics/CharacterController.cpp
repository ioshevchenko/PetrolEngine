#include "CharacterController.hpp"
#include "PhysicsWorld.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace physics {

    namespace {
        constexpr uint32_t kStaticMask = 1u << 0;
        constexpr float kPi = 3.14159265358979323846f;

        core::math::Quaternion pureYawQuaternion(const core::math::Quaternion& q) {
            const float lenSq = q.lengthSq();
            if (!(lenSq > 1e-8f) || !std::isfinite(lenSq))
                return core::math::Quaternion::identity();
            const float yawRad = q.normalized().yaw() * (kPi / 180.f);
            return core::math::Quaternion(0.f, 0.f, std::sin(yawRad * 0.5f),
                                          std::cos(yawRad * 0.5f));
        }

        core::math::Vector3 upVector(UpAxis axis) {
            switch (axis) {
                case UpAxis::X: return {1.f, 0.f, 0.f};
                case UpAxis::Y: return {0.f, 1.f, 0.f};
                case UpAxis::Z:
                default:        return {0.f, 0.f, 1.f};
            }
        }
    }

    struct CharacterController::Impl {
        CharacterControllerOptions options;
        float radius = 30.f;
        float height = 165.f;
        float maxFloorAngleDegrees = 70.f;
        float maxHardFloorAngleDegrees = -1.f;
        float uphillCost = 0.2f;
        bool highQuality = false;
        bool stiff = false;
        float restitutionSqrt = 0.f;
        float uphillCostAccum = 0.f;   // observe-only telemetry
        float uphillCostLimit = 1.f;   // threshold kept for telemetry compatibility
        float uphillCostStep = 0.02f;  // overwritten by dt each step
        uint32_t frameCounter = 0;
        bool stepActive = false;
        bool depenetrationPassEnabled = true;
        uint32_t collisionMask = kStaticMask;
        std::vector<BodyId> ignoredBodies;
        std::vector<BodyId> frameIgnore;
        BackFaceMode backFaceMode = BackFaceMode::CollideWithBackFaces;

        core::math::Vector3 up{0.f, 0.f, 1.f};
        core::math::Vector3 position{0, 0, 0}; // feet/origin at the capsule bottom
        core::math::Vector3 velocity{0, 0, 0};
        core::math::Quaternion orientation = core::math::Quaternion::identity();
        core::math::Vector3 groundNormal{0, 0, 1};
        bool groundNormalStable = false;
        core::math::Vector3 surfaceVelocity{0, 0, 0};
        core::math::Vector3 surfaceAngularVelocity{0, 0, 0};
        BodyId groundBody = INVALID_BODY;
        bool groundedFlag = false;

        std::vector<CharacterContact> contacts;

        // Moving-platform carry bookkeeping (transform delta).
        BodyId carryBody = INVALID_BODY;
        core::math::Vector3 carryPos{0, 0, 0};
        core::math::Quaternion carryRot = core::math::Quaternion::identity();

        float scale = 100.f;
        float skin = 1.1f;
        float backoff = 1.0f;
        float stickDown = 50.f;
        float walkableCos = 0.342f;
        float hardWalkableCos = -2.f;

        struct SweepHit {
            bool hit = false;
            bool walkable = false;
            float fraction = 1.f;
            core::math::Vector3 resolvedFeet{0, 0, 0};
            core::math::Vector3 normal{0, 0, 1};
            core::math::Vector3 point{0, 0, 0};
            BodyId body = INVALID_BODY;
        };

        [[nodiscard]] float effectiveWalkableCos() const {
            return std::max(walkableCos, hardWalkableCos);
        }

        [[nodiscard]] int iterationCap() const { return highQuality ? 4 : 3; }
        [[nodiscard]] int penetrationDivisor() const { return highQuality ? 1 : 2; }
        [[nodiscard]] int verticalSkipDivisor() const { return highQuality ? 1 : 5; }
        [[nodiscard]] float directMoveThreshold() const {
            return highQuality ? 0.f : 3.f * (scale / 100.f);
        }

        [[nodiscard]] const std::vector<BodyId>& activeIgnore() const {
            return stepActive ? frameIgnore : ignoredBodies;
        }

        void addFrameIgnore(BodyId body) {
            if (!stepActive || body == INVALID_BODY) return;
            if (std::find(frameIgnore.begin(), frameIgnore.end(), body) == frameIgnore.end())
                frameIgnore.push_back(body);
        }

        void refreshConfig() {
            scale = 100.f;
            UpAxis axis = UpAxis::Z;
            if (auto& w = PhysicsWorld::instance(); w.ready()) {
                scale = w.unitsPerMetre();
                axis = w.upAxis();
            }
            up = upVector(axis);
            skin = 0.011f * scale;
            backoff = 0.01f * scale;
            const float stickOpt = options.stickToFloorStepDown >= 0.f
                                       ? options.stickToFloorStepDown : 0.5f * scale;
            stickDown = stickOpt > 0.f ? stickOpt : 0.5f * scale;
            walkableCos = std::cos(degreesToRadians(maxFloorAngleDegrees));
            hardWalkableCos = maxHardFloorAngleDegrees >= 0.f
                                  ? std::cos(degreesToRadians(maxHardFloorAngleDegrees))
                                  : -2.f;
        }

        static float degreesToRadians(float degrees) {
            constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
            return std::clamp(degrees, 0.1f, 89.9f) * kDegToRad;
        }

        bool isWalkable(const core::math::Vector3& normal) const {
            return normal.dot(up) > effectiveWalkableCos();
        }

        void updateUphillCost(float normalUp) {
            if (normalUp > effectiveWalkableCos()) {
                const float b = uphillCostAccum - uphillCostStep;
                uphillCostAccum = (b <= 1.f) ? std::max(b, 0.f) : 1.f;
            } else {
                uphillCostAccum += 2.f * uphillCostStep;
            }
        }

        SweepHit sweepCapsule(const core::math::Vector3& feet,
                              const core::math::Vector3& delta) {
            SweepHit out;
            auto& w = PhysicsWorld::instance();
            if (!w.ready()) return out;
            const float length = delta.length();
            if (length <= 1e-6f) return out;
            out.resolvedFeet = feet + delta;
            const core::math::Vector3 dir = delta * (1.f / length);
            const float halfHeight = height * 0.5f;
            const core::math::Vector3 centre = feet + up * halfHeight;
            const core::math::Vector3 from = centre - dir * backoff;
            const core::math::Vector3 to = centre + delta + dir * backoff;
            const RaycastHit hit = w.capsuleCast(
                from, to, radius, halfHeight, collisionMask, &activeIgnore(), false,
                backFaceMode == BackFaceMode::CollideWithBackFaces);
            if (!hit.hit) return out;
            const float contactDistance = hit.fraction * (length + 2.f * backoff) - backoff;
            if (contactDistance >= length + skin) return out;
            // Resolve 1.1 cm short of the contact without clamping: when the current position is
            // already within the resting skin, the sweep backs the character out along the sweep
            // direction to restore the 1.1 cm gap (backoff 1.0 < skin 1.1 guarantees a following
            // sweep starts outside the surface). Do not apply that backward travel to a
            // fraction-0 (already overlapping) contact: pushing along -delta can launch the
            // character up/back through the surface instead of resolving along the contact normal.
            const float allowed = hit.fraction <= 1e-6f ? 0.f : contactDistance - skin;
            out.hit = true;
            out.fraction = hit.fraction;
            out.resolvedFeet = feet + dir * allowed;
            out.normal = hit.normal;
            if (out.normal.length() > 1e-5f) out.normal = out.normal.normalize();
            else out.normal = dir * -1.f;
            // Mesh winding can be inverted (Diesel/render convention) and Jolt's convex
            // shape-cast on triangle edges may then report a face normal pointing the wrong way.
            // Reconstruct the outward contact normal from the contact point on the obstacle to
            // the capsule axis at the moment of contact; exact for the spherical caps/sides and
            // correct on mesh edges/seams.
            const float castLength = length + 2.f * backoff;
            const core::math::Vector3 contactCentre = from + dir * (hit.fraction * castLength);
            const float cylHalf = std::max(halfHeight - radius, 0.01f);
            const core::math::Vector3 rel = hit.point - contactCentre;
            const float along = std::clamp(rel.dot(up), -cylHalf, cylHalf);
            const core::math::Vector3 axisPoint = contactCentre + up * along;
            const core::math::Vector3 toAxis = axisPoint - hit.point;
            const float axisDistance = toAxis.length();
            if (axisDistance > 0.05f * radius &&
                std::fabs(axisDistance - radius) <= std::max(1.f, 0.25f * radius)) {
                out.normal = toAxis * (1.f / axisDistance);
            }
            out.walkable = out.normal.dot(up) > effectiveWalkableCos();
            updateUphillCost(out.normal.dot(up));
            out.point = hit.point;
            out.body = hit.body;
            return out;
        }

        // High-quality/direct multi-plane horizontal move: walkable contacts keep the full 3D
        // normal and remaining z (unless the character is grounded and not rising, in which case
        // non-walkable contacts are flattened to vertical walls); leftover delta is relaxed
        // against all accumulated planes. Velocity is not modified.
        bool horizontalMultiPlaneMove(core::math::Vector3& feet, core::math::Vector3 delta,
                                      float velocityUp,
                                      core::math::Vector3* outWalkableNormal = nullptr,
                                      BodyId* outWalkableBody = nullptr) {
            const core::math::Vector3 initialDelta = delta;
            const int maxIterations = iterationCap();
            std::vector<core::math::Vector3> planes;
            planes.reserve(static_cast<size_t>(maxIterations));
            bool hadWalkable = false;
            for (int iter = 0; iter < maxIterations; ++iter) {
                if (delta.dot(delta) <= 1e-10f) break;
                const SweepHit hit = sweepCapsule(feet, delta);
                if (!hit.hit) {
                    feet = feet + delta;
                    break;
                }
                contacts.push_back({hit.normal, hit.point, hit.body});
                const core::math::Vector3 target = feet + delta;
                feet = hit.resolvedFeet;
                core::math::Vector3 remaining = target - feet;
                core::math::Vector3 normal = hit.normal;
                const bool walkable = hit.walkable;
                if (!walkable && velocityUp <= 0.f) {
                    remaining = remaining - up * remaining.dot(up);
                    normal = normal - up * normal.dot(up);
                    if (normal.dot(normal) <= 1e-8f) break;
                    normal = normal.normalize();
                } else if (walkable) {
                    hadWalkable = true;
                    if (outWalkableNormal) *outWalkableNormal = hit.normal;
                    if (outWalkableBody) *outWalkableBody = hit.body;
                }
                if (normal.dot(normal) <= 1e-8f) break;
                planes.push_back(normal);
                for (int pass = 0; pass < 5; ++pass) {
                    bool changed = false;
                    for (const auto& plane : planes) {
                        const float d = remaining.dot(plane);
                        if (d < 1e-4f) {
                            remaining = remaining - plane * d;
                            changed = true;
                        }
                    }
                    if (!changed) break;
                }
                delta = remaining;
                if (delta.dot(initialDelta) <= 0.f) break;
            }
            return hadWalkable;
        }

        // Low-quality/airborne simple horizontal slide: single contact plane per iteration with
        // restitution applied to both the remaining delta and velocity.
        bool horizontalSimpleMove(core::math::Vector3& feet, core::math::Vector3 delta,
                                  core::math::Vector3& velocity,
                                  core::math::Vector3* outWalkableNormal = nullptr,
                                  BodyId* outWalkableBody = nullptr) {
            const int maxIterations = iterationCap();
            bool hadWalkable = false;
            for (int iter = 0; iter < maxIterations; ++iter) {
                if (delta.dot(delta) <= 1e-10f) break;
                const SweepHit hit = sweepCapsule(feet, delta);
                if (!hit.hit) {
                    feet = feet + delta;
                    break;
                }
                contacts.push_back({hit.normal, hit.point, hit.body});
                const core::math::Vector3 target = feet + delta;
                feet = hit.resolvedFeet;
                core::math::Vector3 remaining = target - feet;
                const core::math::Vector3 n = hit.normal;
                const float d = remaining.dot(n);
                remaining = remaining - n * d;
                const float reflected = d < 0.f ? -d * restitutionSqrt : d;
                delta = remaining + n * reflected;
                const float vd = velocity.dot(n);
                if (vd < 0.f) {
                    const float vrefl = -vd * restitutionSqrt;
                    velocity = velocity + n * (vrefl - vd);
                }
                if (hit.walkable) {
                    hadWalkable = true;
                    if (outWalkableNormal) *outWalkableNormal = hit.normal;
                    if (outWalkableBody) *outWalkableBody = hit.body;
                }
            }
            return hadWalkable;
        }

        // Vertical sweep: a walkable hit resolves at the resting gap and records the support; a
        // non-walkable hit adds the body to the per-step ignore set and projects both the
        // remaining delta and velocity onto the contact plane. Pure vertical moves on a
        // high-quality mover run the dual-cast and pick the direction-conservative resolved z.
        bool verticalMove(core::math::Vector3& feet, float deltaUp, bool allowSupport,
                          core::math::Vector3& outNormal, BodyId& outBody,
                          core::math::Vector3* velocity = nullptr) {
            const int maxIterations = iterationCap();
            core::math::Vector3 remaining = up * deltaUp;
            for (int iter = 0; iter < maxIterations; ++iter) {
                if (remaining.dot(remaining) <= 1e-10f) break;
                SweepHit hit;
                const bool pureVertical =
                    std::fabs(remaining.x) <= 1e-5f && std::fabs(remaining.y) <= 1e-5f &&
                    std::fabs(remaining.z) > 1e-5f;
                if (highQuality && pureVertical) {
                    const SweepHit first = sweepCapsule(feet, remaining);
                    const SweepHit second = sweepCapsule(feet, remaining);
                    const bool movingUp = remaining.dot(up) >= 0.f;
                    auto better = [&](const SweepHit& a, const SweepHit& b) {
                        if (!a.hit) return b.hit;
                        if (!b.hit) return false;
                        return movingUp ? (a.resolvedFeet.dot(up) < b.resolvedFeet.dot(up))
                                        : (a.resolvedFeet.dot(up) > b.resolvedFeet.dot(up));
                    };
                    hit = better(first, second) ? second : first;
                } else {
                    hit = sweepCapsule(feet, remaining);
                }
                if (!hit.hit) {
                    feet = feet + remaining;
                    return false;
                }
                const core::math::Vector3 target = feet + remaining;
                feet = hit.resolvedFeet;
                remaining = target - feet;
                if (hit.walkable && allowSupport) {
                    outNormal = hit.normal;
                    outBody = hit.body;
                    return true;
                }
                addFrameIgnore(hit.body);
                const float d = remaining.dot(hit.normal);
                if (d < 0.f) remaining = remaining - hit.normal * d;
                if (velocity) {
                    const float vd = velocity->dot(hit.normal);
                    if (vd < 0.f) *velocity = *velocity - hit.normal * vd;
                }
            }
            return false;
        }

        // Penetration pass: query the capsule at its current position and push the movement target
        // out of overlaps. At most one push is applied per call; the push is lengthened by 0.1 cm
        // and only the part not already covered by the intended motion is added to the target.
        // Standing overlaps verticalize their push and report the support body.
        void depenetrate(const core::math::Vector3& position, core::math::Vector3& target,
                         bool wasStanding, const core::math::Vector3& standingNormal,
                         bool& outStanding, BodyId& outStandingBody) {
            outStanding = false;
            outStandingBody = INVALID_BODY;
            if (!depenetrationPassEnabled) return;
            auto& w = PhysicsWorld::instance();
            if (!w.ready()) return;
            const float halfHeight = height * 0.5f;
            const core::math::Vector3 centre = position + up * halfHeight;
            const auto contacts = w.overlapCapsuleAnalytic(
                centre, radius, halfHeight, collisionMask, &activeIgnore(),
                backFaceMode == BackFaceMode::CollideWithBackFaces);
            if (contacts.empty()) return;

            bool priority = false;
            for (const auto& c : contacts) {
                if (c.body != INVALID_BODY &&
                    w.getBodyMotionType(c.body) == MotionType::Kinematic) {
                    priority = true;
                    break;
                }
            }
            const size_t limit = priority ? contacts.size()
                                          : std::min<size_t>(contacts.size(), 20);
            const float pushBias = 0.1f * (scale / 100.f);
            bool pushed = false;
            for (size_t i = 0; i < limit; ++i) {
                const auto& c = contacts[i];
                if (c.body == INVALID_BODY) continue;
                const bool special = w.getBodyMotionType(c.body) == MotionType::Kinematic;
                if (priority && !special) {
                    addFrameIgnore(c.body);
                    continue;
                }
                if (!w.bodyMoverDepenetrationEnabled(c.body)) continue;
                if (c.depth <= 1e-4f) continue;
                core::math::Vector3 n = c.normal;
                const float nl = n.length();
                if (nl < 1e-4f) continue;
                n = n * (1.f / nl);
                const float nUp = n.dot(up);
                core::math::Vector3 push = n * c.depth;
                float slopeThreshold = walkableCos;
                float slopeOverride = 0.f;
                if (w.getBodySlopeCosOverride(c.body, slopeOverride))
                    slopeThreshold = slopeOverride;
                if (nUp > slopeThreshold) {
                    outStanding = true;
                    outStandingBody = c.body;
                    // Standing overlap pushes are verticalized.
                    push = up * push.dot(up);
                }
                if (wasStanding && -push.dot(up) > standingNormal.dot(up)) {
                    const float d = push.dot(standingNormal);
                    push = push - standingNormal * d;
                }
                if (!special) addFrameIgnore(c.body);
                if (!pushed) {
                    const float len = push.length();
                    if (len > 1e-4f) {
                        push = push * ((len + pushBias) / len);
                        const core::math::Vector3 motion = target - position;
                        const float pp = push.dot(push);
                        const float covered = push.dot(motion);
                        if (covered < pp) {
                            target = target + push * (1.f - covered / pp);
                            pushed = true;
                        }
                    }
                }
            }
        }

        struct CarryDelta {
            bool valid = false;
            BodyId body = INVALID_BODY;
            core::math::Vector3 worldDelta{0, 0, 0};
        };

        // Applies the support pose delta captured at the end of the previous step. Horizontal
        // motion is applied in full; vertical motion is clamped to upward-only so a support moving
        // down never pulls the character through it. Also samples the existing support body's
        // surface linear/angular velocity for this step.
        CarryDelta applyPlatformCarry(float dt, bool wasGrounded, float desiredUp) {
            CarryDelta out;
            surfaceVelocity = {0, 0, 0};
            surfaceAngularVelocity = {0, 0, 0};
            auto& w = PhysicsWorld::instance();
            if (dt <= 0.f || !w.ready() || !wasGrounded) return out;

            if (desiredUp <= 1e-4f && carryBody != INVALID_BODY && groundBody == carryBody &&
                w.bodyGivesStandingVelocity(carryBody) && w.isBodyActive(carryBody)) {
                core::math::Vector3 bp;
                core::math::Quaternion br;
                w.getBodyTransform(carryBody, bp, br);
                core::math::Vector3 delta = bp - carryPos;
                const core::math::Quaternion dq = br * carryRot.inverse();
                if (std::fabs(dq.w) < 0.9999995f) {
                    const core::math::Vector3 offset = position - carryPos;
                    const core::math::Vector3 swung = dq.rotate(offset);
                    delta = delta + (swung - offset);
                }
                if (delta.dot(delta) > 1e-10f) {
                    const float deltaUp = delta.dot(up);
                    const core::math::Vector3 horizontal = delta - up * deltaUp;
                    const core::math::Vector3 applied =
                        horizontal + up * std::max(deltaUp, 0.f);
                    position = position + applied;
                    out.valid = true;
                    out.body = carryBody;
                    out.worldDelta = delta;
                }
            }

            if (groundBody != INVALID_BODY && w.bodyGivesStandingVelocity(groundBody)) {
                const core::math::Vector3 linear = w.getBodyLinearVelocity(groundBody);
                if (linear.dot(linear) > 1e-8f) {
                    surfaceVelocity = linear;
                } else if (out.valid && out.body == groundBody) {
                    surfaceVelocity = out.worldDelta * (1.f / dt);
                }
                surfaceAngularVelocity = w.getBodyAngularVelocity(groundBody);
            }
            return out;
        }

        // Stores the current support pose for the next step's carry transform. Only standing
        // contacts on flagged bodies with a downward velocity component are snapshotted.
        void updatePlatformSnapshot() {
            auto& w = PhysicsWorld::instance();
            if (!w.ready() || !groundedFlag || groundBody == INVALID_BODY ||
                velocity.dot(up) >= 0.f || !w.bodyGivesStandingVelocity(groundBody) ||
                !w.isBodyActive(groundBody)) {
                carryBody = INVALID_BODY;
                return;
            }
            core::math::Vector3 bp;
            core::math::Quaternion br;
            w.getBodyTransform(groundBody, bp, br);
            carryBody = groundBody;
            carryPos = bp;
            carryRot = br;
        }

        // Refreshes surface linear/angular velocity from the final support of this step. A
        // transform-delta carry velocity is kept when a kinematic body reports zero linear
        // velocity (for example after a direct transform update).
        void updateSurfaceSampling(bool supported, BodyId supportBody, float dt,
                                   const CarryDelta& carry) {
            surfaceVelocity = {0, 0, 0};
            surfaceAngularVelocity = {0, 0, 0};
            auto& w = PhysicsWorld::instance();
            if (!supported || supportBody == INVALID_BODY || !w.ready() ||
                !w.bodyGivesStandingVelocity(supportBody)) {
                return;
            }
            const core::math::Vector3 linear = w.getBodyLinearVelocity(supportBody);
            if (linear.dot(linear) > 1e-8f) {
                surfaceVelocity = linear;
            } else if (carry.valid && carry.body == supportBody) {
                surfaceVelocity = carry.worldDelta * (1.f / dt);
            }
            surfaceAngularVelocity = w.getBodyAngularVelocity(supportBody);
        }
    };

    CharacterController::CharacterController(const CharacterControllerOptions& options)
        : m_impl(std::make_unique<Impl>()) {
        m_impl->options = options;
        m_impl->radius = options.radius > 0.f ? options.radius : 30.f;
        m_impl->height = options.height > 0.f ? options.height : 165.f;
        m_impl->maxFloorAngleDegrees = options.maxFloorAngleDegrees;
        m_impl->maxHardFloorAngleDegrees = options.maxHardFloorAngleDegrees;
        m_impl->uphillCost = options.uphillCost >= 0.f ? options.uphillCost : 0.2f;
        m_impl->highQuality = options.highQuality;
        m_impl->stiff = options.stiff;
        m_impl->restitutionSqrt =
            options.restitution > 0.f ? std::sqrt(options.restitution) : 0.f;
        m_impl->backFaceMode = options.backFaceMode;
        m_impl->refreshConfig();
        m_impl->position = {0, 0, 0};
        m_impl->velocity = {0, 0, 0};
        m_impl->groundNormal = m_impl->up;
    }

    CharacterController::~CharacterController() = default;

    CharacterController::CharacterController(const CharacterController& other)
        : m_impl(std::make_unique<Impl>()) {
        m_impl->options = other.m_impl->options;
        m_impl->radius = other.m_impl->radius;
        m_impl->height = other.m_impl->height;
        m_impl->maxFloorAngleDegrees = other.m_impl->maxFloorAngleDegrees;
        m_impl->maxHardFloorAngleDegrees = other.m_impl->maxHardFloorAngleDegrees;
        m_impl->uphillCost = other.m_impl->uphillCost;
        m_impl->highQuality = other.m_impl->highQuality;
        m_impl->stiff = other.m_impl->stiff;
        m_impl->restitutionSqrt = other.m_impl->restitutionSqrt;
        m_impl->uphillCostAccum = other.m_impl->uphillCostAccum;
        m_impl->uphillCostLimit = other.m_impl->uphillCostLimit;
        m_impl->uphillCostStep = other.m_impl->uphillCostStep;
        m_impl->frameCounter = other.m_impl->frameCounter;
        m_impl->collisionMask = other.m_impl->collisionMask;
        m_impl->depenetrationPassEnabled = other.m_impl->depenetrationPassEnabled;
        m_impl->ignoredBodies = other.m_impl->ignoredBodies;
        m_impl->backFaceMode = other.m_impl->backFaceMode;
        m_impl->refreshConfig();
        m_impl->position = other.m_impl->position;
        m_impl->velocity = other.m_impl->velocity;
        m_impl->orientation = other.m_impl->orientation;
        m_impl->groundNormal = other.m_impl->groundNormal;
        m_impl->groundNormalStable = other.m_impl->groundNormalStable;
        m_impl->surfaceVelocity = other.m_impl->surfaceVelocity;
        m_impl->surfaceAngularVelocity = other.m_impl->surfaceAngularVelocity;
        m_impl->groundBody = other.m_impl->groundBody;
        m_impl->groundedFlag = other.m_impl->groundedFlag;
        m_impl->carryBody = other.m_impl->carryBody;
        m_impl->carryPos = other.m_impl->carryPos;
        m_impl->carryRot = other.m_impl->carryRot;
    }

    CharacterController& CharacterController::operator=(const CharacterController& other) {
        if (this == &other) return *this;
        CharacterController copy(other);
        *this = std::move(copy);
        return *this;
    }

    CharacterController::CharacterController(CharacterController&& other) noexcept = default;
    CharacterController& CharacterController::operator=(CharacterController&& other) noexcept = default;

    void CharacterController::setPosition(const core::math::Vector3& p) {
        m_impl->refreshConfig();
        const bool moved = (p - m_impl->position).dot(p - m_impl->position) > 1e-6f;
        m_impl->position = p;
        if (moved) {
            m_impl->groundedFlag = false;
            m_impl->groundNormal = m_impl->up;
            m_impl->groundNormalStable = false;
            m_impl->groundBody = INVALID_BODY;
            m_impl->carryBody = INVALID_BODY;
            m_impl->surfaceVelocity = {0, 0, 0};
            m_impl->surfaceAngularVelocity = {0, 0, 0};
        }
    }

    const core::math::Vector3& CharacterController::position() const {
        return m_impl->position;
    }

    void CharacterController::setVelocity(const core::math::Vector3& v) {
        m_impl->velocity = v;
    }

    const core::math::Vector3& CharacterController::velocity() const {
        return m_impl->velocity;
    }

    void CharacterController::setOrientation(const core::math::Quaternion& orientation) {
        m_impl->orientation = orientation;
    }

    const core::math::Quaternion& CharacterController::orientation() const {
        return m_impl->orientation;
    }

    bool CharacterController::setSize(float radius, float height) {
        radius = radius > 0.f ? radius : m_impl->radius;
        height = height > 0.f ? height : m_impl->height;
        if (std::fabs(radius - m_impl->radius) < 1e-4f &&
            std::fabs(height - m_impl->height) < 1e-4f) {
            return true;
        }
        auto& w = PhysicsWorld::instance();
        if (w.ready()) {
            m_impl->refreshConfig();
            const core::math::Vector3 centre = m_impl->position + m_impl->up * (height * 0.5f);
            const auto overlaps = w.overlapCapsule(
                centre, radius, height * 0.5f, m_impl->collisionMask, &m_impl->ignoredBodies);
            for (const auto& c : overlaps) {
                if (c.depth > std::max(0.5f, 0.005f * m_impl->scale))
                    return false;
            }
        }
        m_impl->radius = radius;
        m_impl->height = height;
        return true;
    }

    float CharacterController::radius() const { return m_impl->radius; }
    float CharacterController::height() const { return m_impl->height; }

    void CharacterController::setMaxFloorAngleDegrees(float degrees) {
        m_impl->maxFloorAngleDegrees = degrees;
        m_impl->refreshConfig();
    }

    float CharacterController::maxFloorAngleDegrees() const {
        return m_impl->maxFloorAngleDegrees;
    }

    void CharacterController::setMaxHardFloorAngleDegrees(float degrees) {
        m_impl->maxHardFloorAngleDegrees = degrees;
        m_impl->options.maxHardFloorAngleDegrees = degrees;
        m_impl->refreshConfig();
    }

    float CharacterController::maxHardFloorAngleDegrees() const {
        return m_impl->maxHardFloorAngleDegrees;
    }

    void CharacterController::setRestitution(float restitution) {
        restitution = restitution > 0.f ? restitution : 0.f;
        m_impl->restitutionSqrt = restitution > 0.f ? std::sqrt(restitution) : 0.f;
        m_impl->options.restitution = restitution;
    }

    float CharacterController::restitution() const {
        return m_impl->restitutionSqrt * m_impl->restitutionSqrt;
    }

    void CharacterController::setUphillCost(float cost) {
        m_impl->uphillCost = cost >= 0.f ? cost : 0.f;
        m_impl->options.uphillCost = m_impl->uphillCost;
    }

    float CharacterController::uphillCost() const {
        return m_impl->uphillCost;
    }

    void CharacterController::setHighQuality(bool highQuality) {
        m_impl->highQuality = highQuality;
        m_impl->options.highQuality = highQuality;
    }

    bool CharacterController::highQuality() const {
        return m_impl->highQuality;
    }

    void CharacterController::setStiff(bool stiff) {
        m_impl->stiff = stiff;
        m_impl->options.stiff = stiff;
    }

    bool CharacterController::stiff() const {
        return m_impl->stiff;
    }

    void CharacterController::setDepenetrationEnabled(bool enabled) {
        m_impl->depenetrationPassEnabled = enabled;
    }

    bool CharacterController::depenetrationEnabled() const {
        return m_impl->depenetrationPassEnabled;
    }

    float CharacterController::accumulatedUphillCost() const {
        return m_impl->uphillCostAccum;
    }

    void CharacterController::setIgnoredBodies(std::vector<BodyId> ids) {
        m_impl->ignoredBodies = std::move(ids);
    }

    const std::vector<BodyId>& CharacterController::ignoredBodies() const {
        return m_impl->ignoredBodies;
    }

    void CharacterController::setCollisionMask(uint32_t mask) {
        m_impl->collisionMask = mask;
    }

    uint32_t CharacterController::collisionMask() const { return m_impl->collisionMask; }

    void CharacterController::setBackFaceMode(BackFaceMode mode) {
        m_impl->backFaceMode = mode;
        m_impl->options.backFaceMode = mode;
    }

    BackFaceMode CharacterController::backFaceMode() const { return m_impl->backFaceMode; }

    void CharacterController::step(float dt, const core::math::Vector3& desiredVelocity,
                                   const core::math::Vector3& gravity) {
        if (dt <= 0.f) return;
        auto& w = PhysicsWorld::instance();
        if (!w.ready()) {
            const core::math::Vector3 v = desiredVelocity + gravity * dt;
            m_impl->velocity = v;
            m_impl->position = m_impl->position + v * dt;
            m_impl->groundedFlag = false;
            m_impl->contacts.clear();
            m_impl->surfaceVelocity = {0, 0, 0};
            m_impl->surfaceAngularVelocity = {0, 0, 0};
            m_impl->carryBody = INVALID_BODY;
            m_impl->orientation = pureYawQuaternion(m_impl->orientation);
            return;
        }
        m_impl->refreshConfig();

        const core::math::Vector3 up = m_impl->up;
        const bool wasGrounded = m_impl->groundedFlag;
        const float desiredUp = desiredVelocity.dot(up);
        const core::math::Vector3 callerHoriz = desiredVelocity - up * desiredUp;
        const float gravityUp = gravity.dot(up);

        m_impl->contacts.clear();
        m_impl->uphillCostStep = dt;
        ++m_impl->frameCounter;
        m_impl->frameIgnore = m_impl->ignoredBodies;
        m_impl->stepActive = true;

        const auto carry = m_impl->applyPlatformCarry(dt, wasGrounded, desiredUp);

        core::math::Vector3 feet = m_impl->position;
        core::math::Vector3 velocity = desiredVelocity + gravity * dt;
        const core::math::Vector3 baseTarget = feet + velocity * dt;
        core::math::Vector3 target = baseTarget;
        bool overlapStanding = false;
        BodyId overlapBody = INVALID_BODY;
        if (m_impl->frameCounter % static_cast<uint32_t>(m_impl->penetrationDivisor()) == 0) {
            m_impl->depenetrate(feet, target, wasGrounded, m_impl->groundNormal,
                                overlapStanding, overlapBody);
        }
        const core::math::Vector3 penPush = target - baseTarget;
        const core::math::Vector3 penHoriz =
            penPush - up * penPush.dot(up);

        // Rotating supports carry the character's yaw while it is grounded and moving downward.
        const float omegaZ = m_impl->surfaceAngularVelocity.z;
        if (wasGrounded && velocity.dot(up) < 0.f && omegaZ * omegaZ > 1e-6f) {
            m_impl->orientation =
                m_impl->orientation * core::math::Quaternion({0.f, 0.f, 1.f}, omegaZ * dt);
        }

        bool supported = false;
        bool verticalHit = false;
        bool verticalSkipped = false;
        core::math::Vector3 supportNormal = up;
        BodyId supportBody = INVALID_BODY;
        core::math::Vector3 walkNormal{0, 0, 0};
        BodyId walkBody = INVALID_BODY;

        const auto moveAlong = [&](core::math::Vector3 along) {
            if (along.dot(along) <=
                m_impl->directMoveThreshold() * m_impl->directMoveThreshold()) {
                feet = feet + along;
                return false;
            }
            const bool multiPlane = (wasGrounded && velocity.dot(up) < 0.f) || m_impl->stiff;
            if (multiPlane)
                return m_impl->horizontalMultiPlaneMove(
                    feet, along, velocity.dot(up), &walkNormal, &walkBody);
            return m_impl->horizontalSimpleMove(feet, along, velocity, &walkNormal, &walkBody);
        };

        if (wasGrounded && desiredUp <= 1e-4f) {
            core::math::Vector3 horizontal = callerHoriz * dt + penHoriz;
            float verticalDelta = desiredUp * dt + gravityUp * dt * dt + penPush.dot(up);
            float alongZ = 0.f;
            float slopeDrop = 0.f;
            const core::math::Vector3 n = m_impl->groundNormal;
            const float nUp = n.dot(up);
            const float speedSq = velocity.dot(velocity);
            const float surfaceSq = m_impl->surfaceVelocity.dot(m_impl->surfaceVelocity);
            if (m_impl->groundNormalStable && wasGrounded && speedSq > 4.f * surfaceSq &&
                nUp > 1e-4f) {
                const core::math::Vector3 nHoriz = n - up * nUp;
                const float rise = -horizontal.dot(nHoriz) / nUp;
                if (rise > 0.f) {
                    const float h2 = horizontal.dot(horizontal);
                    const float denom = h2 + (m_impl->uphillCost * rise) *
                                                  (m_impl->uphillCost * rise);
                    const float scale = denom > 1e-8f ? std::sqrt(h2 / denom) : 0.f;
                    horizontal = horizontal * scale;
                    alongZ = scale * rise;
                    verticalDelta -= alongZ;
                } else if (rise < 0.f) {
                    verticalDelta += rise;
                    slopeDrop = rise;
                }
            }
            moveAlong(horizontal + up * alongZ);
            m_impl->frameIgnore = m_impl->ignoredBodies;
            const uint32_t skipDivisor =
                static_cast<uint32_t>(m_impl->verticalSkipDivisor());
            const bool skipVerticalSolve =
                wasGrounded && velocity.dot(up) < 0.f && skipDivisor > 1u &&
                (m_impl->frameCounter % skipDivisor) != 0u;
            if (skipVerticalSolve) {
                if (m_impl->groundNormalStable) feet = feet + up * slopeDrop;
                verticalSkipped = true;
            } else {
                verticalHit = m_impl->verticalMove(feet, verticalDelta, true, supportNormal,
                                                   supportBody, &velocity);
            }
        } else {
            core::math::Vector3 vh = callerHoriz;
            float verticalDelta = velocity.dot(up) * dt;
            if (!wasGrounded && std::fabs(desiredUp) < 1e-5f) {
                const float storedUp = m_impl->velocity.dot(up);
                if (std::fabs(storedUp) > 1e-5f) {
                    velocity = velocity + up * storedUp;
                    verticalDelta = velocity.dot(up) * dt;
                    vh = velocity - up * velocity.dot(up);
                }
            }
            core::math::Vector3 horizontal = vh * dt + penHoriz;
            verticalDelta += penPush.dot(up);
            moveAlong(horizontal);
            m_impl->frameIgnore = m_impl->ignoredBodies;
            verticalHit = m_impl->verticalMove(feet, verticalDelta, true, supportNormal,
                                               supportBody, &velocity);
        }

        if (verticalSkipped) {
            // Preserve last frame's standing support while the vertical solve is cadence-skipped.
            supported = true;
            supportNormal = m_impl->groundNormal;
            supportBody = m_impl->groundBody != INVALID_BODY ? m_impl->groundBody
                                                             : overlapBody;
        } else if (!verticalHit && overlapStanding) {
            supported = true;
            supportNormal = m_impl->groundNormal;
            if (overlapBody != INVALID_BODY) supportBody = overlapBody;
        } else {
            supported = verticalHit;
        }

        m_impl->position = feet;
        const bool previousSupported = m_impl->groundedFlag;
        const float previousNormalDot =
            previousSupported ? m_impl->groundNormal.dot(supportNormal) : -1.f;
        m_impl->groundedFlag = supported;
        if (supported) {
            if (!verticalSkipped) {
                static constexpr float kStableNormalCos = 0.9962f;
                m_impl->groundNormalStable = previousSupported &&
                    previousNormalDot >= kStableNormalCos &&
                    m_impl->isWalkable(supportNormal);
            }
            m_impl->groundNormal = supportNormal;
            m_impl->groundBody = supportBody;
        } else {
            m_impl->groundNormalStable = false;
            m_impl->groundNormal = up;
            m_impl->groundBody = INVALID_BODY;
        }
        m_impl->velocity = velocity;
        m_impl->orientation = pureYawQuaternion(m_impl->orientation);
        m_impl->updateSurfaceSampling(supported, supportBody, dt, carry);
        m_impl->updatePlatformSnapshot();
        m_impl->stepActive = false;
        m_impl->frameIgnore.clear();
    }

    bool CharacterController::stickToFloor() {
        auto& w = PhysicsWorld::instance();
        if (!w.ready()) return false;
        m_impl->refreshConfig();
        core::math::Vector3 feet = m_impl->position;
        core::math::Vector3 normal = m_impl->up;
        BodyId body = INVALID_BODY;
        m_impl->frameIgnore = m_impl->ignoredBodies;
        m_impl->stepActive = true;
        const bool hit = m_impl->verticalMove(feet, -m_impl->stickDown, true, normal, body);
        m_impl->stepActive = false;
        m_impl->frameIgnore.clear();
        if (!hit) {
            m_impl->groundedFlag = false;
            m_impl->groundNormalStable = false;
            m_impl->groundBody = INVALID_BODY;
            m_impl->groundNormal = m_impl->up;
            m_impl->surfaceVelocity = {0, 0, 0};
            m_impl->surfaceAngularVelocity = {0, 0, 0};
            m_impl->carryBody = INVALID_BODY;
            return false;
        }
        m_impl->position = feet;
        m_impl->groundedFlag = true;
        m_impl->groundNormalStable = false;
        m_impl->groundNormal = normal;
        m_impl->groundBody = body;
        return true;
    }

    bool CharacterController::grounded() const {
        return m_impl->groundedFlag;
    }

    BodyId CharacterController::groundBody() const {
        return m_impl->groundedFlag ? m_impl->groundBody : INVALID_BODY;
    }

    const core::math::Vector3& CharacterController::groundNormal() const {
        return m_impl->groundNormal;
    }

    const core::math::Vector3& CharacterController::surfaceVelocity() const {
        return m_impl->surfaceVelocity;
    }

    const core::math::Vector3& CharacterController::surfaceAngularVelocity() const {
        return m_impl->surfaceAngularVelocity;
    }

    const std::vector<CharacterContact>& CharacterController::contacts() const {
        return m_impl->contacts;
    }

    const CharacterControllerOptions& CharacterController::options() const {
        return m_impl->options;
    }

} // namespace physics
