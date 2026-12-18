#include "RayCastService.hpp"
#include "GameObject.hpp"
#include "ObjectMembership.hpp"
#include "PhysicsMetadata.hpp"
#include "core/Math/Hash64.hpp"
#include <cstdio>
#include <cstdlib>

namespace world {

bool RayCastService::isMoverRayType(uint64_t hash) {
    static const uint64_t kMover = core::math::Hash64::hashString("mover", 0);
    return hash == kMover;
}

std::vector<physics::RaycastHit> RayCastService::run(const RayQuery& q) {
    auto& phys = physics::PhysicsWorld::instance();
    // Always the *All* form: the caller filters the list afterwards (filterHit) and takes the
    // first survivor, so handing it a single closest contact that its own filter then rejects
    // would report "nothing hit" for a spot that plainly has ground under it.
    return q.sphereCastRadius > 0.f ? phys.sphereCastAll(q.from, q.to, q.sphereCastRadius)
                                    : phys.raycastAll(q.from, q.to);
}

std::optional<RayHitResult> RayCastService::filterHit(const physics::RaycastHit& h, const RayQuery& q) {
    // PETROL_SHOT_DEBUG: companion/AI gunfire goes through World:raycast_all with ONLY a category
    // filter + "ignore_unit" (passing no "ray_type" at all), so every miss on a target that should
    // plainly be in the line of fire bottoms out at one of the rejections below — print which,
    // capped, instead of guessing from static analysis alone.
    static const bool shotDebug = std::getenv("PETROL_SHOT_DEBUG") != nullptr;
    static int shotDebugPrints = 0;
    const auto logReject = [&](const char* why) {
        if (!shotDebug || shotDebugPrints >= 200 || !q.hasCategoryMask) return;
        ++shotDebugPrints;
        GameObject* owner = GameObject::byBody(h.body);
        std::printf("[shotray] REJECT #%d why=%s body=%u owner='%s' category=%d mask=0x%llx\n",
                    shotDebugPrints, why, h.body,
                    owner ? owner->getName().tostring().c_str() : "-",
                    owner ? world::objectMembership().categoryOf(owner) : -1,
                    (unsigned long long)q.categoryMask);
    };

    GameObject* u = GameObject::byBody(h.body);
    if (!u || !GameObject::isLive(u)) { logReject(!u ? "no_owning_unit" : "unit_not_live"); return std::nullopt; }
    if (q.hasCategoryMask && !world::objectMembership().matches(u, q.categoryMask)) {
        logReject("outside_category_mask");
        return std::nullopt;
    }
    for (const GameObject* ig : q.ignore)
        if (ig == u) { logReject("ignored_unit"); return std::nullopt; }
    for (const uint32_t ib : q.ignoreBodies)
        if (ib == h.body) { logReject("ignored_body"); return std::nullopt; }

    // Resolve the exact body that was hit so we can name it and apply ray-type filtering.
    const auto* rec = u->bodyById(h.body);
    if (rec) {
        // ai_vision specifically: design doc 2026-08-30-ai-civilian-hostage-design.md Gap 2
        // flagged, as a KNOWN consequence of the "block unless explicitly removed" approximation
        // below, that "an AI character body [would block ai_vision] if it survived the category
        // filter" -- confirmed live: TeamAI's verified-attention raycast (coplogicbase.lua:682,
        // ray_type "ai_vision") flickers `verified` on/off whenever ANY other character (a
        // teammate, a cop, a bystander) happens to stand between shooter and target, since every
        // character body defaults to blocking. The recovered base-ray-type rule (a body's
        // set starts as {"body"} only; every other type -- "ai_vision" included -- must be
        // explicitly added by its template) means a character template that never adds
        // "ai_vision" can never block it, independent of remove_ray_type. Carving that out here
        // (character bodies never block ai_vision) is narrower than reverting to the full
        // add-list rule for every ray type, so it doesn't touch the wall-blocking regression
        // (S21-S23) the approximation below exists to protect.
        static const uint64_t kAiVision = core::math::Hash64::hashString("ai_vision", 0);
        const bool isCharacterBody =
            u->componentState().hasCapability(world::ObjectCapability::CharacterBody);
        const auto answersType = [&](uint64_t rt) {
            if (isMoverRayType(rt)) {
                // "mover" is a distinct bool, not a ray-type-set membership: the character
                // mover never sees a body flagged collides_with_mover=false (the player walks
                // through it). Unmodelled base ray set is deliberately NOT consulted here --
                // a "body mover" ray must still hit plain `static` floors.
                return world::physicsMetadata().collidesWithMover(*u, h.body);
            } else if (rt == kAiVision && isCharacterBody) {
                // Never blocks -- see comment above. Kept even though the add-list rule below
                // would very likely drop character bodies on its own (their templates are not
                // among the four that add ai_vision): this carve-out was put in for an observed,
                // reproduced bug, and removing it is a separate change that needs its own
                // evidence.
                return false;
            }
            return world::physicsMetadata().answersRayType(*u, h.body, rt);
        };
        // Query construction selects body by default; explicit positive types form an OR mask,
        // including "body mover".
        static const uint64_t kBody = core::math::Hash64::hashString("body", 0);
        bool answers = q.rayTypes.empty() && answersType(kBody);
        for (const uint64_t rt : q.rayTypes) answers = answers || answersType(rt);
        if (!answers) {
            logReject("ray_type");
            return std::nullopt;
        }
    }
    if (shotDebug && q.hasCategoryMask && shotDebugPrints < 200) {
        ++shotDebugPrints;
        std::printf("[shotray] ACCEPT #%d body=%u owner='%s' bodyName='%s'\n",
                    shotDebugPrints, h.body, u->getName().tostring().c_str(),
                    rec ? rec->name.c_str() : "-");
    }

    RayHitResult r;
    r.unit = u;
    r.point = h.point;
    r.normal = h.normal;
    r.distance = core::math::Vector3(h.point.x - q.from.x, h.point.y - q.from.y, h.point.z - q.from.z).length();
    // `direction` is the shot's unit direction. Damage and impact code derive everything
    // directional from it (CopActionHurt's direction_vec, GameplayCentralManager:play_impact_flesh).
    core::math::Vector3 dir(q.to.x - q.from.x, q.to.y - q.from.y, q.to.z - q.from.z);
    if (const float len = dir.length(); len > 1e-6f)
        dir = core::math::Vector3(dir.x / len, dir.y / len, dir.z / len);
    r.direction = dir;
    r.bodyName = rec ? rec->name : std::string();
    return r;
}

} // namespace world
