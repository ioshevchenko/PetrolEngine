// Pure unit-state predicates matching the registration/enabled/visibility contract.
#include "test_main.hpp"
#include "world/GameObjectLifecycle.hpp"
#include "world/ObjectMembership.hpp"
#include "world/UnitStateRules.hpp"

namespace st = world::unit_state;

TEST_CASE(unit_state_category_does_not_gate_tick_and_limit0_deletes) {
    // The tick predicate has no category or Lua-active term; category only affects mask queries.
    CHECK(st::shouldTick(true, false, true));
    CHECK(!st::shouldTick(true, false, false));   // disabled unit leaves active list
    CHECK(!st::shouldTick(false, false, true));
    CHECK(st::categoryMatches(3, 1ull << 3));
    CHECK(!st::categoryMatches(0, ~1ull));            // masks without bit 0 miss it (usual case)

    // Category-limit policy uses strict count > limit; a limit of 0 evicts/deletes any unit
    // entering the category.
    CHECK(!st::categoryLimitExceeded(0, 0));
    CHECK(st::categoryLimitExceeded(1, 0));
    CHECK(!st::categoryLimitExceeded(10, 10));
    CHECK(st::categoryLimitExceeded(11, 10));
    // Dual limit sums target + partner bucket counts; equality is allowed.
    CHECK(!st::categoryDualLimitExceeded(4, 6, 10));
    CHECK(st::categoryDualLimitExceeded(4, 7, 10));
    // Timed policy expires when elapsed >= seconds (float subtraction).
    CHECK(!st::categoryTimedExpired(10.f, 8.f, 2.5f));
    CHECK(st::categoryTimedExpired(10.f, 8.f, 2.f));
    CHECK(st::categoryTimedExpired(10.f, 10.f, 0.f));

    // Native bucket ordering: enabled inserts at head (front); disabled at tail (back).
    // Policy evicts tail while count > limit: enabled-only bucket is FIFO (oldest evicted).
    std::vector<int> bucket;
    st::categoryBucketInsert(bucket, 1, true);
    st::categoryBucketInsert(bucket, 2, true);
    st::categoryBucketInsert(bucket, 3, true);
    CHECK(bucket.front() == 3); // newest enabled at head
    CHECK(bucket.back() == 1);  // oldest enabled at tail
    CHECK(st::categoryBucketEvictTail(bucket) == 1);
    CHECK(bucket.size() == 2u);
    // Disabled unit goes to tail and is the first evicted.
    st::categoryBucketInsert(bucket, 9, false);
    CHECK(bucket.back() == 9);
    CHECK(st::categoryBucketEvictTail(bucket) == 9);
}

TEST_CASE(unit_state_effective_visibility_and_link_ancestors) {
    CHECK(st::effectiveRenderVisible(true, true, false, true));
    CHECK(!st::effectiveRenderVisible(true, false, false, true));
    CHECK(!st::effectiveRenderVisible(false, true, false, true)); // disabled hides graphics
    CHECK(!st::effectiveRenderVisible(true, true, true, true));   // permanent render off
    CHECK(!st::effectiveRenderVisible(true, true, false, false)); // linked ancestor hidden

    // Native body bit matrix: actor exists only when unit bit 2 AND body bit 1 are both set.
    CHECK(st::bodyActive(true, true));
    CHECK(!st::bodyActive(false, true));   // body enabled while unit disabled: no actor
    CHECK(!st::bodyActive(true, false));   // unit enabled with authored-disabled body: off
}

namespace {
    struct LifecycleSink {
        int calls = 0;
        GameObject* lastUnit = nullptr;
        world::GameObjectLifecycleEvent lastEvent = world::GameObjectLifecycleEvent::LogicalDeletion;
    };

    void recordLifecycle(void* context, GameObject* unit, world::GameObjectLifecycleEvent event) {
        auto* sink = static_cast<LifecycleSink*>(context);
        ++sink->calls;
        sink->lastUnit = unit;
        sink->lastEvent = event;
    }
}

TEST_CASE(gameobject_lifecycle_seam_notifies_and_owner_checked_uninstall) {
    auto& lifecycle = world::gameObjectLifecycle();
    LifecycleSink sink;
    int foreignOwner = 0;
    int storage = 0;
    auto* unit = reinterpret_cast<GameObject*>(&storage);

    lifecycle.install(&recordLifecycle, &sink);
    CHECK(lifecycle.installed());
    lifecycle.notify(unit, world::GameObjectLifecycleEvent::LogicalDeletion);
    CHECK_EQ(sink.calls, 1);
    CHECK(sink.lastUnit == unit);
    CHECK(sink.lastEvent == world::GameObjectLifecycleEvent::LogicalDeletion);
    lifecycle.notify(unit, world::GameObjectLifecycleEvent::Destruction);
    CHECK_EQ(sink.calls, 2);
    CHECK(sink.lastEvent == world::GameObjectLifecycleEvent::Destruction);

    // A teardown from another owner must not clear the installed hook.
    lifecycle.uninstall(&foreignOwner);
    CHECK(lifecycle.installed());
    lifecycle.notify(unit, world::GameObjectLifecycleEvent::LogicalDeletion);
    CHECK_EQ(sink.calls, 3);

    lifecycle.uninstall(&sink);
    CHECK(!lifecycle.installed());
    lifecycle.notify(unit, world::GameObjectLifecycleEvent::Destruction);
    CHECK_EQ(sink.calls, 3);   // no-op with no runtime attached
}

namespace {
    struct MembershipSink {
        int matchCalls = 0;
        int applyCalls = 0;
        int addedCalls = 0;
        int removedCalls = 0;
        int stateCalls = 0;
        int clearedCalls = 0;
        int destroyedCalls = 0;
        int32_t lastApplied = -1;
    };

    bool membershipMatches(void* context, const GameObject*, uint64_t mask) {
        ++static_cast<MembershipSink*>(context)->matchCalls;
        return mask == (1ull << 12);
    }
    int32_t membershipCategoryOf(void*, const GameObject*) { return 12; }
    void membershipApplyInitial(void* context, GameObject*, int32_t category) {
        auto* sink = static_cast<MembershipSink*>(context);
        ++sink->applyCalls;
        sink->lastApplied = category;
    }
    void membershipUnitAdded(void* context, GameObject*) { ++static_cast<MembershipSink*>(context)->addedCalls; }
    void membershipUnitRemoved(void* context, GameObject*) { ++static_cast<MembershipSink*>(context)->removedCalls; }
    void membershipUnitStateChanged(void* context, GameObject*) { ++static_cast<MembershipSink*>(context)->stateCalls; }
    void membershipUnitsCleared(void* context) { ++static_cast<MembershipSink*>(context)->clearedCalls; }
    void membershipUnitDestroyed(void* context, GameObject*) { ++static_cast<MembershipSink*>(context)->destroyedCalls; }
    void membershipSceneUpdated(void*, core::Scene&, float) {}
}

TEST_CASE(object_membership_seam_dispatches_and_owner_checked_uninstall) {
    auto& membership = world::objectMembership();
    MembershipSink sink;
    int foreignOwner = 0;
    auto* unit = reinterpret_cast<GameObject*>(&sink);
    CHECK(!membership.installed());

    world::ObjectMembershipHooks hooks;
    hooks.matches = &membershipMatches;
    hooks.categoryOf = &membershipCategoryOf;
    hooks.applyInitialCategory = &membershipApplyInitial;
    hooks.unitAdded = &membershipUnitAdded;
    hooks.unitRemoved = &membershipUnitRemoved;
    hooks.unitStateChanged = &membershipUnitStateChanged;
    hooks.unitsCleared = &membershipUnitsCleared;
    hooks.unitDestroyed = &membershipUnitDestroyed;
    hooks.sceneUpdated = &membershipSceneUpdated;
    membership.install(hooks, &sink);
    CHECK(membership.installed());
    CHECK(membership.matches(unit, 1ull << 12));
    CHECK(!membership.matches(unit, 1ull << 3));
    CHECK_EQ(sink.matchCalls, 2);
    CHECK_EQ(membership.categoryOf(unit), 12);
    membership.applyInitialCategory(unit, 7);
    CHECK_EQ(sink.applyCalls, 1);
    CHECK_EQ(sink.lastApplied, 7);
    membership.notifyUnitAdded(unit);
    membership.notifyUnitStateChanged(unit);
    membership.notifyUnitRemoved(unit);
    membership.notifyUnitsCleared();
    membership.notifyUnitDestroyed(unit);
    CHECK_EQ(sink.addedCalls, 1);
    CHECK_EQ(sink.stateCalls, 1);
    CHECK_EQ(sink.removedCalls, 1);
    CHECK_EQ(sink.clearedCalls, 1);
    CHECK_EQ(sink.destroyedCalls, 1);

    // A teardown from another owner must not clear the installed provider.
    membership.uninstall(&foreignOwner);
    CHECK(membership.installed());
    membership.uninstall(&sink);
    CHECK(!membership.installed());
    CHECK(!membership.matches(unit, 1ull << 12));
    CHECK_EQ(membership.categoryOf(unit), -1);
}
