#include "test_main.hpp"
#include "world/AnimationPoseApplication.hpp"
#include "core/Math/Hash64.hpp"

TEST_CASE(animation_pose_policy_applies_direct_children_except_explicit_root) {
    const uint64_t root = core::math::Hash64::hashString("root_point", 0);
    const uint64_t ordinaryDirectChild = core::math::Hash64::hashString("Hips", 0);
    CHECK(world::shouldApplySkeletonPose(ordinaryDirectChild, root));
    CHECK(!world::shouldApplySkeletonPose(root, root));
}

TEST_CASE(animation_pose_policy_keeps_head_clip_rotation_without_ik) {
    const uint64_t head = core::math::Hash64::hashString("Head", 0);
    const uint64_t hand = core::math::Hash64::hashString("RightHand", 0);
    CHECK(world::shouldApplyClipRotation(head, false));
    CHECK(world::shouldApplyClipRotation(hand, false));
    CHECK(!world::shouldApplyClipRotation(head, true));
    CHECK(world::shouldApplyClipRotation(hand, true));
}
