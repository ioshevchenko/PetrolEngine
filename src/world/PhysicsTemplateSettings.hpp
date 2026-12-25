#ifndef PETROLENGINE_PHYSICSTEMPLATESETTINGS_HPP
#define PETROLENGINE_PHYSICSTEMPLATESETTINGS_HPP

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "physics/PhysicsWorld.hpp"

namespace core {
    // Per-template physics properties from the game's settings file. -1 means unset.
    struct BodyTemplate {
        int noCollision = -1;                    // query shape, no simulation contact response
        int collidesWithMover = -1;              // -1 unset, 0 false, 1 true
        int keyframed = -1;                      // keyframed="true"  -> Kinematic, follows a node
        int pushedByMover = -1;                  // pushed_by_mover="true" -> simulated (Dynamic)
        int giveStandingVelocity = -1;
        int collisionForceFromMover = -1;
        int ignoreStatic = -1;
        int editorOnly = -1;                     // editor_only="true" -> no gameplay physics
        std::vector<uint64_t> addRay, removeRay; // resolved ray-type set (add wins over remove)
        std::string collisionClass;
        int minorBody = -1;
        int collidesWithWheels = -1;
        int getStandingWeight = -1;
        int sweep = -1;
        int twoSided = -1;
        int findable = -1;
        int editable = -1;
        int collidesWithCloth = -1;
        int hardware = -1;
        int synchronized = -1;
        float windCoefficient = -1.f;          // -1 = not stated
        float waterDensity = -1.f;             // -1 = not stated
        int collisionScriptFilter = -1;
        float collisionScriptQuietTime = -1.f;
        float kickVelocity = -1.f;             // -1 = not stated
        float collisionScriptFilterSpeed = -1.f; // -1 = not stated
        bool moverCallback = false;
    };

    struct CollisionClassDef {
        uint64_t bit = 0;          // membership bit in the body's 64-bit class mask
        bool ignoreNormal = false; // does not include the unclassed/default class bit
        std::vector<int> autoCategories;
        uint64_t collideMask = 0;  // classes this class accepts
    };

    struct CollisionSettings {
        std::unordered_map<std::string, CollisionClassDef> classes;
        uint64_t defaultCollideMask = 1ull; // unclassed bodies accept every class
    };

    // Global defaults from the physics settings (<physics parameter=... value=...>).
    // -1 means "not present", leaving the physics backend's own default unchanged.
    struct PhysicsDefaults {
        float friction = -1.f;
        float restitution = -1.f;
        float linearDamping = -1.f;
        float angularDamping = -1.f;
        // Global collision shell added to primitive/convex shapes (mesh_mopp is exact and does
        // not use it). Original physics settings default is 2.5 cm; per-shape padding is added
        // on top (a `padding="-2.5"` authored on stair boxes cancels this default exactly).
        float collisionRadius = 2.5f;
    };

    struct PhysicsSettings {
        PhysicsDefaults defaults;
        CollisionSettings collision;
        std::unordered_map<std::string, BodyTemplate> templates;
    };

    using PhysicsSettingsProvider = std::function<const PhysicsSettings&()>;

    // Runtime-owned parser seam: core reads neutral settings without knowing the file format.
    // Storage lives in PetrolEngine.dll so external modules and the shared Scene agree.
    PhysicsSettingsProvider& physicsSettingsProvider();
    void setPhysicsSettingsProvider(PhysicsSettingsProvider provider);
    const PhysicsSettings& physicsSettings();

    inline physics::BodyCollisionFilter makeBodyCollisionFilter(
            const PhysicsSettings& settings,
            const std::string& collisionClass, int unitCategory,
            int32_t collisionGroup, uint32_t collidesWithMask, bool hasGroups,
            uint64_t ownerUnit) {
        const CollisionSettings& cs = settings.collision;
        const CollisionClassDef* def = nullptr;
        if (!collisionClass.empty()) {
            if (const auto it = cs.classes.find(collisionClass); it != cs.classes.end())
                def = &it->second;
        }
        if (!def && unitCategory >= 0) {
            for (const auto& [name, candidate] : cs.classes) {
                if (std::find(candidate.autoCategories.begin(),
                              candidate.autoCategories.end(),
                              unitCategory) != candidate.autoCategories.end()) {
                    def = &candidate;
                    break;
                }
            }
        }
        physics::BodyCollisionFilter filter;
        if (def) {
            filter.ownClasses = def->bit;
            filter.collidesWithClasses = def->collideMask;
        } else {
            filter.ownClasses = 1ull;
            filter.collidesWithClasses = cs.defaultCollideMask;
        }
        const int group = collisionGroup >= 0 ? collisionGroup : 0;
        filter.ownGroupBit = (group >= 0 && group < 32) ? (1u << group) : 1u;
        filter.collidesWithGroups = collidesWithMask;
        filter.hasGroups = hasGroups;
        filter.ownerUnit = ownerUnit;
        return filter;
    }
}

#endif
