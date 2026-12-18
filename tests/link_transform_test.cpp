// Native-style Unit:link SceneNode reparenting helpers (two-object all-roots link, three-object
// branch alignment, world-preserving unlink) — header-only math tested against SceneNode trees.
#include "test_main.hpp"
#include "world/SceneNode.hpp"
#include "world/LinkTransform.hpp"
#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"

#include <cmath>
#include <memory>
#include <vector>

using core::math::Quaternion;
using core::math::Vector3;
using world::AttachmentTransform;
using world::WorldPose;

namespace {
    Quaternion rotZ(float deg) {
        const float r = deg * 3.14159265358979323846f / 180.f;
        return Quaternion(Vector3(0.f, 0.f, 1.f), r);
    }
    bool nearVec(const Vector3& a, const Vector3& b, float eps = 0.01f) {
        return std::fabs(a.x - b.x) <= eps && std::fabs(a.y - b.y) <= eps &&
               std::fabs(a.z - b.z) <= eps;
    }
    bool nearQuat(const Quaternion& a, const Quaternion& b, float eps = 0.001f) {
        const float d = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
        return std::fabs(1.f - d) <= eps;
    }
    bool nearPose(const WorldPose& a, const WorldPose& b, float eps = 0.01f) {
        return nearVec(a.position, b.position, eps) && nearQuat(a.rotation, b.rotation);
    }
}

// Case 2: every top-level model root is reparented under the parent bone preserving world pose.
TEST_CASE(link_transform_case2_reparents_all_roots_world_preserving) {
    SceneNode unit(core::Idstring("unit"), Vector3(100.f, 200.f, 300.f), rotZ(30.f));
    SceneNode bone(core::Idstring("bone"), Vector3(15.f, -5.f, 40.f), rotZ(70.f));
    bone.setParent(&unit);
    std::unique_ptr<SceneNode> r1(new SceneNode(core::Idstring("r1"), Vector3(3.f, 4.f, 5.f), rotZ(10.f)));
    std::unique_ptr<SceneNode> r2(new SceneNode(core::Idstring("r2"), Vector3(-8.f, 2.f, 1.f), rotZ(-25.f)));
    SceneNode* r1raw = r1.get();
    SceneNode* r2raw = r2.get();
    unit.addChild(std::move(r1));
    unit.addChild(std::move(r2));
    // Move bone away from unit so reparenting is non-trivial.
    bone.setPosition(Vector3(25.f, 10.f, -7.f));
    const WorldPose oldR1 = world::captureWorldPose(*r1raw);
    const WorldPose oldR2 = world::captureWorldPose(*r2raw);
    CHECK(oldR1.position.x != oldR2.position.x);

    world::reparentPreservingWorld(*r1raw, &bone);
    world::reparentPreservingWorld(*r2raw, &bone);
    CHECK(nearPose(world::captureWorldPose(*r1raw), oldR1));
    CHECK(nearPose(world::captureWorldPose(*r2raw), oldR2));

    // Both roots now follow the bone as it moves/rotates.
    const WorldPose boneBefore = world::captureWorldPose(bone);
    const AttachmentTransform local1 = world::captureAttachmentTransform(bone, *r1raw);
    const AttachmentTransform local2 = world::captureAttachmentTransform(bone, *r2raw);
    bone.setPosition(boneBefore.position + Vector3(10.f, 20.f, 0.f));
    bone.setRotation(rotZ(115.f));
    const WorldPose boneAfter = world::captureWorldPose(bone);
    const WorldPose expected1 = {
        boneAfter.position + boneAfter.rotation.rotate(local1.position),
        boneAfter.rotation * local1.rotation};
    const WorldPose expected2 = {
        boneAfter.position + boneAfter.rotation.rotate(local2.position),
        boneAfter.rotation * local2.rotation};
    CHECK(nearPose(world::captureWorldPose(*r1raw), expected1));
    CHECK(nearPose(world::captureWorldPose(*r2raw), expected2));
}

// Case 3: only the branch root containing the locator is reparented, so the locator coincides
// with the target; nested locals are included and other top-level roots stay untouched.
TEST_CASE(link_transform_case3_aligns_branch_and_leaves_other_roots) {
    SceneNode unit(core::Idstring("unit"), Vector3(40.f, -20.f, 10.f), rotZ(20.f));
    std::unique_ptr<SceneNode> branch(new SceneNode(core::Idstring("branch"), Vector3(1.f, 2.f, 3.f), rotZ(5.f)));
    std::unique_ptr<SceneNode> mid(new SceneNode(core::Idstring("mid"), Vector3(4.f, 0.f, 1.f), rotZ(35.f)));
    std::unique_ptr<SceneNode> locator(new SceneNode(core::Idstring("locator"), Vector3(2.f, -1.f, 6.f), rotZ(-15.f)));
    SceneNode* branchRaw = branch.get();
    SceneNode* midRaw = mid.get();
    SceneNode* locatorRaw = locator.get();
    mid->addChild(std::move(locator));
    branch->addChild(std::move(mid));
    std::unique_ptr<SceneNode> other(new SceneNode(core::Idstring("other"), Vector3(-5.f, 7.f, 2.f), rotZ(80.f)));
    SceneNode* otherRaw = other.get();
    unit.addChild(std::move(branch));
    unit.addChild(std::move(other));

    SceneNode target(core::Idstring("target"), Vector3(500.f, 600.f, 700.f), rotZ(-40.f));
    std::vector<SceneNode*> roots{branchRaw, otherRaw};
    CHECK(world::findBranchRoot(locatorRaw, roots) == branchRaw);

    AttachmentTransform rel;
    CHECK(world::branchRelativeTransform(*branchRaw, *locatorRaw, rel));
    const AttachmentTransform local = world::inverseAttachment(rel);
    branchRaw->setParent(&target);
    branchRaw->setPosition(local.position);
    branchRaw->setRotation(local.rotation);

    // Locator now sits on the target's world pose.
    CHECK(nearPose(world::captureWorldPose(*locatorRaw), world::captureWorldPose(target),
                   0.05f));
    // Unrelated top-level root did not move.
    CHECK(world::findBranchRoot(midRaw, roots) == branchRaw);
    CHECK(otherRaw->getParent() == &unit);

    // Repeated alignment still finds the branch via the owned root list (even though its parent
    // is the target bone, not the unit root) and is idempotent.
    CHECK(world::findBranchRoot(locatorRaw, roots) == branchRaw);
    AttachmentTransform rel2;
    CHECK(world::branchRelativeTransform(*branchRaw, *locatorRaw, rel2));
    const AttachmentTransform local2 = world::inverseAttachment(rel2);
    CHECK(nearVec(local2.position, local.position, 0.001f));
    CHECK(nearQuat(local2.rotation, local.rotation, 0.001f));

    // Target moves: locator follows automatically.
    target.setPosition(target.getPosition() + Vector3(50.f, 0.f, 0.f));
    CHECK(nearPose(world::captureWorldPose(*locatorRaw), world::captureWorldPose(target),
                   0.05f));
}

// Unlink: keep every linked root's world pose, move the GameObject root to the orientation object's
// live world pose, and re-parent roots under it with recomputed locals.
TEST_CASE(link_transform_unlink_rebases_root_and_preserves_roots) {
    SceneNode root(core::Idstring("unit"), Vector3(500.f, 500.f, 500.f), rotZ(10.f));
    SceneNode bone(core::Idstring("bone"), Vector3(-30.f, 70.f, 15.f), rotZ(55.f));
    std::unique_ptr<SceneNode> orient(new SceneNode(core::Idstring("orientation_object"),
                                                   Vector3(12.f, 14.f, 16.f), rotZ(25.f)));
    std::unique_ptr<SceneNode> r1(new SceneNode(core::Idstring("r1"), Vector3(1.f, 2.f, 3.f), rotZ(-10.f)));
    std::unique_ptr<SceneNode> r2(new SceneNode(core::Idstring("r2"), Vector3(4.f, 5.f, 6.f), rotZ(45.f)));
    SceneNode* orientRaw = orient.get();
    SceneNode* r1Raw = r1.get();
    SceneNode* r2Raw = r2.get();
    // orientation_object lives under a model root (as in .object model trees).
    r1->addChild(std::move(orient));
    root.addChild(std::move(r1));
    root.addChild(std::move(r2));

    // Link both model roots under the bone.
    world::reparentPreservingWorld(*r1Raw, &bone);
    world::reparentPreservingWorld(*r2Raw, &bone);
    const WorldPose newRootPose = world::captureWorldPose(*orientRaw);
    const WorldPose savedR1 = world::captureWorldPose(*r1Raw);
    const WorldPose savedR2 = world::captureWorldPose(*r2Raw);

    // Unlink: root gets orientation world pose; roots are re-parented under root preserving world.
    root.setParent(nullptr);
    root.setPosition(newRootPose.position);
    root.setRotation(newRootPose.rotation);
    for (auto [node, saved] : {std::pair{r1Raw, savedR1}, std::pair{r2Raw, savedR2}}) {
        const Quaternion invRoot = newRootPose.rotation.inverse();
        node->setParent(&root);
        node->setRotation((invRoot * saved.rotation).normalized());
        node->setPosition(invRoot.rotate(saved.position - newRootPose.position));
    }
    // Orientation object was a child of root and inherits the root rebase (same world pose).
    CHECK(nearPose(world::captureWorldPose(*orientRaw), newRootPose, 0.05f));
    CHECK(nearPose(world::captureWorldPose(*r1Raw), savedR1));
    CHECK(nearPose(world::captureWorldPose(*r2Raw), savedR2));
    // Moving the old bone no longer moves the detached roots.
    bone.setPosition(bone.getPosition() + Vector3(100.f, 0.f, 0.f));
    CHECK(nearPose(world::captureWorldPose(*r1Raw), savedR1));
    CHECK(nearPose(world::captureWorldPose(*r2Raw), savedR2));
}

// Linked public transform setter goes directly through the actual parent (parent bone), unlike
// unlinked units which solve the unit root so the orientation node lands on the requested pose.
TEST_CASE(link_transform_public_setter_uses_actual_parent_when_linked) {
    SceneNode bone(core::Idstring("bone"), Vector3(10.f, 20.f, 30.f), rotZ(60.f));
    SceneNode orient(core::Idstring("orientation_object"), Vector3(1.f, 2.f, 3.f), rotZ(5.f));
    orient.setParent(&bone);
    world::setObjectWorldPosition(orient, Vector3(123.f, -45.f, 67.f));
    CHECK(nearVec(orient.getPosition(), Vector3(123.f, -45.f, 67.f)));
    const Quaternion targetRot = rotZ(-90.f);
    world::setObjectWorldRotation(orient, targetRot);
    CHECK(nearQuat(orient.getRotation(), targetRot));
    CHECK(nearVec(orient.getPosition(), Vector3(123.f, -45.f, 67.f)));
    // Bone moves afterwards; the edited local offset follows rigidly.
    const Vector3 localPos = orient.getLocalPosition();
    const Quaternion localRot = orient.getLocalRotation();
    bone.setPosition(bone.getPosition() + Vector3(7.f, 8.f, 9.f));
    const WorldPose boneWorld = world::captureWorldPose(bone);
    CHECK(nearVec(orient.getPosition(),
                  boneWorld.position + boneWorld.rotation.rotate(localPos)));
    CHECK(nearQuat(orient.getRotation(), boneWorld.rotation * localRot));
}
