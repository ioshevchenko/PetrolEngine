// filterHit's ray-type test: which query kinds a physics body actually answers.
//
// filterHit's ray-type test: which query kinds a physics body actually answers.
//
// A body's ray-type set starts as {"body"} ONLY. Every other type -- "ai_vision", "bullet",
// "walk", "vis_graph" -- must be explicitly added, normally by the body template named in the
// .object file. remove_ray_type then subtracts from that.
//
// Scene.cpp resolves the template chain into the body's add-list so the raycast path and the
// per-body ray-type query agree on the same rule.
//
// Of the built-in body templates only a few add "ai_vision" -- `static` (level architecture),
// `animated` (doors), `foliage`, `vehicle`. Everything else is transparent to AI sight, including
// `mover_blocker` and `graph_blocker`: invisible volumes that exist only to constrain movement.
#include "test_main.hpp"
#include "world/RayCastService.hpp"

#include "core/Math/Hash64.hpp"

#include <cstdint>
#include <vector>

using world::bodyAnswersRayType;

namespace {
    uint64_t rt(const char* s) { return core::math::Hash64::hashString(s, 0); }

    // What `static` adds -- every piece of level architecture carries this set, which is why
    // walls block sight and bullets.
    const std::vector<uint64_t> kStaticTemplate{
        rt("sound"), rt("camera"), rt("bullet"), rt("walk"),
        rt("vis_graph"), rt("ai_vision"), rt("equipment_placement") };
    const std::vector<uint64_t> kNone{};
}

TEST_CASE(rayhit_only_body_is_on_by_default) {
    // The case that matters most: a mover_blocker declares no ai_vision, so it must not cut
    // line of sight. Previously this returned true for every type and blinded the AI.
    CHECK(bodyAnswersRayType(kNone, kNone, rt("body")));
    CHECK(!bodyAnswersRayType(kNone, kNone, rt("ai_vision")));
    CHECK(!bodyAnswersRayType(kNone, kNone, rt("bullet")));
    CHECK(!bodyAnswersRayType(kNone, kNone, rt("walk")));
}

TEST_CASE(rayhit_static_template_geometry_blocks_sight_and_bullets) {
    CHECK(bodyAnswersRayType(kStaticTemplate, kNone, rt("ai_vision")));
    CHECK(bodyAnswersRayType(kStaticTemplate, kNone, rt("bullet")));
    CHECK(bodyAnswersRayType(kStaticTemplate, kNone, rt("body")));   // default still on
    CHECK(!bodyAnswersRayType(kStaticTemplate, kNone, rt("bulletproof")));
}

TEST_CASE(rayhit_explicit_opt_out_beats_the_template) {
    // A wall that removes ai_vision stops cutting sight while still stopping bullets.
    const std::vector<uint64_t> removed{ rt("ai_vision") };
    CHECK(!bodyAnswersRayType(kStaticTemplate, removed, rt("ai_vision")));
    CHECK(bodyAnswersRayType(kStaticTemplate, removed, rt("bullet")));
}

TEST_CASE(rayhit_opt_out_is_ray_type_scoped) {
    const std::vector<uint64_t> removed{ rt("bullet") };
    CHECK(bodyAnswersRayType(kStaticTemplate, removed, rt("ai_vision")));
    CHECK(!bodyAnswersRayType(kStaticTemplate, removed, rt("bullet")));
}

TEST_CASE(rayhit_the_body_default_is_itself_subtractable) {
    // physics_settings never ADDS "body" -- it is only ever removed (editor, camera, water,
    // fence, graph_blocker, lock_only, foliage, mover_blocker). So the default has to be
    // removable, or mover_blocker (remove_ray_type="body camera walk bullet") would still
    // answer a plain body query.
    CHECK(!bodyAnswersRayType(kNone, { rt("body") }, rt("body")));
}

TEST_CASE(rayhit_window_and_fence_templates_do_not_block_sight) {
    // Two real templates, spelled out as physics_settings has them. Both are things a player
    // expects to be seen through, and both blocked AI sight under the old rule.
    const std::vector<uint64_t> windowBulletproof{ rt("bulletproof") };
    const std::vector<uint64_t> fence{ rt("mover"), rt("editor"), rt("bag") };
    CHECK(!bodyAnswersRayType(windowBulletproof, kNone, rt("ai_vision")));
    CHECK(!bodyAnswersRayType(fence, kNone, rt("ai_vision")));
}
