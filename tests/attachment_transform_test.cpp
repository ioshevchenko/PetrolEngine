#include "test_main.hpp"
#include "world/AttachmentTransform.hpp"
#include "world/ModelTransform.hpp"
#include "world/SceneNode.hpp"
#include "world/OrientationTransform.hpp"

#include <cmath>
#include <memory>

namespace {
bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

void checkVector(const core::math::Vector3& a, const core::math::Vector3& b) {
    CHECK(near(a.x, b.x));
    CHECK(near(a.y, b.y));
    CHECK(near(a.z, b.z));
}
}

// Regression: three-argument Unit:link aligns the supplied child locator, not the child unit's
// root. The branch root must be reparented because that is where the child mesh hierarchy lives.
TEST_CASE(attachment_link_aligns_child_locator_by_reparenting_its_branch_root) {
    using core::Idstring;
    using core::math::Quaternion;
    using core::math::Vector3;

    SceneNode owner(Idstring("owner"), Vector3(30.f, -20.f, 5.f),
                   Quaternion::fromEuler(15.f, 0.f, 0.f));
    SceneNode target(Idstring("a_weapon_left_front"), Vector3(120.f, 40.f, 170.f),
                    Quaternion::fromEuler(-35.f, 20.f, 5.f));

    auto branch = std::make_unique<SceneNode>(Idstring("model_root"), Vector3(7.f, -3.f, 11.f),
                                             Quaternion::fromEuler(12.f, 5.f, -4.f));
    SceneNode* branchRaw = branch.get();
    auto middle = std::make_unique<SceneNode>(Idstring("middle"), Vector3(-4.f, 9.f, 2.f),
                                             Quaternion::fromEuler(3.f, -8.f, 6.f));
    auto locator = std::make_unique<SceneNode>(Idstring("rp_card"), Vector3(18.f, 6.f, -5.f),
                                              Quaternion::fromEuler(25.f, 4.f, 9.f));
    SceneNode* locatorRaw = locator.get();
    middle->addChild(std::move(locator));
    branch->addChild(std::move(middle));
    owner.addChild(std::move(branch));

    SceneNode* linkedRoot = locatorRaw->alignBranchTo(&target, &owner);

    CHECK(linkedRoot == branchRaw);
    CHECK(branchRaw->getParent() == &target);
    checkVector(locatorRaw->getPosition(), target.getPosition());
    checkVector(locatorRaw->getRotation().xAxis(), target.getRotation().xAxis());
    checkVector(locatorRaw->getRotation().yAxis(), target.getRotation().yAxis());
    checkVector(locatorRaw->getRotation().zAxis(), target.getRotation().zAxis());
}

TEST_CASE(linked_branch_can_follow_the_visual_world_frame_instead_of_its_raw_parent) {
    using core::Idstring;
    using core::math::Quaternion;
    using core::math::Vector3;

    SceneNode owner(Idstring("owner"), Vector3(), Quaternion());
    SceneNode rawParent(Idstring("raw_locator"), Vector3(-68.8f, -27.6f, -46.7f),
                       Quaternion::fromEuler(15.f, 2.f, 1.f));
    auto branch = std::make_unique<SceneNode>(Idstring("weapon_root"), Vector3(3.f, 5.f, -2.f),
                                             Quaternion::fromEuler(4.f, 8.f, -3.f));
    SceneNode* branchRaw = branch.get();
    auto locator = std::make_unique<SceneNode>(Idstring("rp_weapon"), Vector3(10.f, -6.f, 4.f),
                                              Quaternion::fromEuler(20.f, -5.f, 7.f));
    SceneNode* locatorRaw = locator.get();
    branch->addChild(std::move(locator));
    owner.addChild(std::move(branch));
    CHECK(locatorRaw->alignBranchTo(&rawParent, &owner) == branchRaw);

    const Vector3 visualPosition(-53.4f, -38.5f, -46.3f);
    const Quaternion visualRotation = Quaternion::fromEuler(-25.f, 12.f, 9.f);
    CHECK(branchRaw->setWorldTransformThroughLocator(locatorRaw, visualPosition, visualRotation));

    checkVector(locatorRaw->getPosition(), visualPosition);
    checkVector(locatorRaw->getRotation().xAxis(), visualRotation.xAxis());
    checkVector(locatorRaw->getRotation().yAxis(), visualRotation.yAxis());
    checkVector(locatorRaw->getRotation().zAxis(), visualRotation.zAxis());
}

// Regression: two-argument Unit:link keeps the child unit's current world offset. Menu mask code
// then edits that transform with set_mask_offset; later parent motion must preserve the edited
// offset instead of snapping the mask's orientation locator onto Head.
TEST_CASE(attachment_link_replays_the_captured_parent_relative_translation) {
    using core::Idstring;
    using core::math::Quaternion;
    using core::math::Vector3;

    SceneNode parent(Idstring("Head"), Vector3(100.f, 40.f, 170.f),
                    Quaternion::fromEuler(30.f, 0.f, 0.f));
    SceneNode child(Idstring("mask"), Vector3(118.f, 51.f, 176.f),
                   Quaternion::fromEuler(42.f, 5.f, 0.f));

    const world::AttachmentTransform offset = world::captureAttachmentTransform(parent, child);
    parent.setPosition(Vector3(230.f, -15.f, 190.f));
    parent.setRotation(Quaternion::fromEuler(-20.f, 10.f, 3.f));
    const world::AttachmentTransform replayed = world::composeAttachmentTransform(parent, offset);

    // Independently verified invariant: converting the replayed transform back into the moved
    // parent's frame must recover the original captured local translation and rotation.
    SceneNode replay(Idstring("replay"), replayed.position, replayed.rotation);
    const world::AttachmentTransform recovered = world::captureAttachmentTransform(parent, replay);
    checkVector(recovered.position, offset.position);
    checkVector(recovered.rotation.xAxis(), offset.rotation.xAxis());
    checkVector(recovered.rotation.yAxis(), offset.rotation.yAxis());
    checkVector(recovered.rotation.zAxis(), offset.rotation.zAxis());
}

TEST_CASE(mask_rotation_targets_orientation_locator_without_moving_its_world_position) {
    using core::Idstring;
    using core::math::Quaternion;
    using core::math::Vector3;

    SceneNode maskRoot(Idstring("mask"), Vector3(80.f, 25.f, 160.f),
                      Quaternion::fromEuler(10.f, 3.f, 0.f));
    auto locator = std::make_unique<SceneNode>(Idstring("rp_mask"), Vector3(0.f, 14.f, -6.f),
                                              Quaternion::fromEuler(90.f, 0.f, 0.f));
    SceneNode* locatorRaw = locator.get();
    maskRoot.addChild(std::move(locator));
    const Vector3 oldLocatorPosition = locatorRaw->getPosition();
    const Quaternion requested = Quaternion::fromEuler(-25.f, 8.f, 4.f);

    CHECK(maskRoot.setRotationThroughLocator(locatorRaw, requested));

    checkVector(locatorRaw->getPosition(), oldLocatorPosition);
    checkVector(locatorRaw->getRotation().xAxis(), requested.xAxis());
    checkVector(locatorRaw->getRotation().yAxis(), requested.yAxis());
    checkVector(locatorRaw->getRotation().zAxis(), requested.zAxis());
}

// FPCameraPlayerBase writes the FPS unit in two calls: set_position(shoulder), then
// set_rotation(shoulder_rotation). The public GameObject transform targets its orientation object
// (`root_point` in this fixture), not the owning GameObject root. The second call must preserve
// the locator's requested world position even when the bind pose has a large offset/axis rotation.
TEST_CASE(unit_public_transform_places_orientation_object_and_rotation_does_not_move_it) {
    using core::Idstring;
    using core::math::Quaternion;
    using core::math::Vector3;

    SceneNode fps(Idstring("fps_unit"), Vector3(), Quaternion::identity());
    auto rootPoint = std::make_unique<SceneNode>(
        Idstring("root_point"), Vector3(-59.86f, 0.f, 0.f),
        Quaternion::fromEuler(90.f, 0.f, 0.f));
    SceneNode* rootPointRaw = rootPoint.get();
    fps.addChild(std::move(rootPoint));

    const Vector3 shoulderPosition(2449.27f, -10404.14f, 174.02f);
    const Quaternion shoulderRotation = Quaternion::fromEuler(180.f, -0.5f, 2.f);
    world::setOrientationWorldPosition(fps, rootPointRaw, shoulderPosition);
    world::setOrientationWorldRotation(fps, rootPointRaw, shoulderRotation);

    checkVector(rootPointRaw->getPosition(), shoulderPosition);
    checkVector(rootPointRaw->getRotation().xAxis(), shoulderRotation.xAxis());
    checkVector(rootPointRaw->getRotation().yAxis(), shoulderRotation.yAxis());
    checkVector(rootPointRaw->getRotation().zAxis(), shoulderRotation.zAxis());
}

// Native dsl::Model::ShaderParameters::TransformSP returns the concrete Model/SceneNode world
// matrix. A skinned section must not silently fall back to its owning GameObject root.
TEST_CASE(skinned_render_uses_model_object_world_transform_instead_of_unit_root) {
    using core::Idstring;
    using core::math::Quaternion;
    using core::math::Vector3;

    SceneNode modelNode(Idstring("body_model"), Vector3(12.f, 34.f, 56.f),
                       Quaternion::fromEuler(17.f, -9.f, 4.f));
    const world::ModelTransform transform = world::resolveModelTransform(
        &modelNode,
        Vector3(900.f, 800.f, 700.f), Quaternion::fromEuler(-40.f, 20.f, 10.f),
        Vector3(5.f, 6.f, 7.f), Quaternion::fromEuler(30.f, 15.f, -5.f));

    checkVector(transform.position, Vector3(12.f, 34.f, 56.f));
    checkVector(transform.rotation.xAxis(), modelNode.getRotation().xAxis());
    checkVector(transform.rotation.yAxis(), modelNode.getRotation().yAxis());
    checkVector(transform.rotation.zAxis(), modelNode.getRotation().zAxis());
}
