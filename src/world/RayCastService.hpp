#pragma once

#include "core/Math/Vector3.hpp"
#include "core/Math/Hash64.hpp"
#include "physics/PhysicsWorld.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class GameObject;

namespace world {

// A raycast/raycast_all/sphere-cast query, once translated out of the runtime's Lua named-argument
// call convention (`World:raycast("ray", from, to, "<category filter>", mask, ...)`).
// Pure C++ -- no sol2 here. The active runtime's Lua binding is the only place that builds one of
// these from script arguments (its own `parseRayQuery`); this struct is what it hands off.
struct RayQuery {
    bool valid = false;
    core::math::Vector3 from, to;
    // Category masks have one bit per category index (64 max), so the mask must stay 64-bit;
    // absence of a mask is tracked separately.
    bool hasCategoryMask = false;
    uint64_t categoryMask = 0;
    std::vector<const GameObject*> ignore;
    // "ignore_body": individual BODIES to skip, not whole units (standard character controller
    // ground checks walk the hit list this way).
    std::vector<uint32_t> ignoreBodies;
    // "ray_type" tokens the caller asked for, pre-hashed (e.g. the mover ground ray's "body mover").
    std::vector<uint64_t> rayTypes;
    // "sphere_cast_radius": 0 means a line, >0 makes this a swept sphere.
    float sphereCastRadius = 0.f;
    // "report" (valueless flag): returns a plain boolean ("did the ray hit anything that
    // survives filtering") instead of the hit table. Used by `_chk_alert_obstructed`,
    // `coplogicsniper`, `copdamage` suppression checks, all of
    // which only ever test truthiness, so returning the hit table here was harmless in practice,
    // but a caller that does `if ray == true` (rather than `if ray`) would see the wrong thing.
    bool report = false;
};

// Does a body answer this kind of query? The rule (`Body:has_ray_type`): the set starts as
// {"body"} ONLY, every other type is added by the body's template (or the body itself), and
// remove_ray_type subtracts from the result.
//
// This used to be a MORE PERMISSIVE approximation here -- "blocks unless explicitly removed" --
// because the per-template base set was believed unmodelled. It is in fact modelled:
// the runtime's PhysicsMetadata provider carries the resolved `rayTypes` add-list, and
// Body:has_ray_type already answered with this exact rule, so the engine held two different
// answers to the same question and the raycast path used the wrong one.
//
// What that cost, measured against settings/physics_settings.physics_settings: of 46 body
// templates exactly FOUR add "ai_vision" -- `static` (level architecture), `animated` (doors),
// `foliage`, `vehicle`. Everything else is meant to be transparent to AI sight: `dynamic`
// props, `fence`, `window_bulletproof`, `water`, `bag`, and -- worst -- `mover_blocker` and
// `graph_blocker`, which are INVISIBLE volumes placed only to constrain movement. Under the old
// rule every one of them cut line of sight, so an AI could be blinded by an invisible wall, a
// pane of glass, or a dropped bag.
//
// `body` is never add_ray_type'd anywhere in physics_settings, only ever removed -- which is
// exactly why it has to be the default and has to stay subtractable.
inline bool bodyAnswersRayType(const std::vector<uint64_t>& added,
                               const std::vector<uint64_t>& removed,
                               uint64_t rayType) {
    for (const uint64_t r : removed) if (r == rayType) return false;
    for (const uint64_t r : added)   if (r == rayType) return true;
    static const uint64_t kBody = core::math::Hash64::hashString("body", 0);
    return rayType == kBody;
}

// One physics hit resolved and filtered down to what a Lua-facing `hit` table needs -- everything
// the old inline `makeRayHit` computed before building its sol::table.
struct RayHitResult {
    GameObject* unit = nullptr;
    core::math::Vector3 point, normal, direction;
    float distance = 0.f;
    // Name of the specific body that was hit, or empty if the unit has no matching body record.
    std::string bodyName;
};

// Shared raycast/raycast_all query execution and hit filtering, used identically by
// `Unit:raycast()`, `World:raycast()`, and `World:raycast_all()` so the three can never disagree
// about what a query means.
class RayCastService {
public:
    // The ray-type token that means "this is the character mover asking". A body opted out of
    // mover collision (collides_with_mover=false) must not answer it. NOTE: "walk" is NOT this --
    // it's the AI navigation graph; a mover_blocker removes "walk" yet still stops the player.
    static bool isMoverRayType(uint64_t hash);

    // Run a parsed query against the physics world. Always returns every hit along the ray/sweep --
    // per-hit filtering happens in filterHit(), not here, so raycast (first survivor) and
    // raycast_all (every survivor) can share one query path.
    static std::vector<physics::RaycastHit> run(const RayQuery& q);

    // Resolve one physics hit to a reportable hit, or nullopt if it must not be reported at all:
    // no owning unit, a dead unit, filtered by category_mask/ignore_unit/ignore_body, or a mover
    // ray hitting a body flagged collides_with_mover=false.
    static std::optional<RayHitResult> filterHit(const physics::RaycastHit& h, const RayQuery& q);
};

} // namespace world
