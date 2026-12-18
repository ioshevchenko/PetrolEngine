// Phase B of docs/scripting-state-cleanup.md: ScriptCallbackRegistry owns the real script
// callable, while consumers hold only a handle. These tests pin down the ownership/expiry
// contract without linking sol2/LuaJIT (ScriptCallback.cpp is compiled directly in).
#include "test_main.hpp"
#include "scripting/ScriptCallback.hpp"

#include <memory>
#include <string>

namespace {
    using scripting::ScriptCallbackRegistry;
}

TEST_CASE(scriptcallback_own_invokes_with_typed_arguments) {
    auto registry = std::make_shared<ScriptCallbackRegistry>();
    int received = 0;
    float receivedY = 0.f;

    auto cb = registry->own<void(int, float)>([&](int x, float y) {
        received = x;
        receivedY = y;
    });

    CHECK(cb.valid());
    cb(7, 1.5f);
    CHECK_EQ(received, 7);
    CHECK(receivedY == 1.5f);
}

TEST_CASE(scriptcallback_invalidate_all_turns_handles_into_noops) {
    auto registry = std::make_shared<ScriptCallbackRegistry>();
    int calls = 0;
    auto cb = registry->own<void()>([&] { ++calls; });

    CHECK(cb.valid());
    cb();
    CHECK_EQ(calls, 1);

    registry->invalidateAll();

    CHECK(!cb.valid());
    cb();
    CHECK_EQ(calls, 1);
    CHECK(registry->empty());
}

TEST_CASE(scriptcallback_copy_shares_one_entry_and_last_handle_releases_it) {
    auto registry = std::make_shared<ScriptCallbackRegistry>();
    int calls = 0;
    auto cb = registry->own<void()>([&] { ++calls; });
    CHECK_EQ(registry->size(), std::size_t{1});

    auto copy = cb;
    CHECK(copy.valid());
    CHECK_EQ(registry->size(), std::size_t{1});

    cb.reset();
    CHECK(!cb.valid());
    CHECK(copy.valid());
    CHECK_EQ(registry->size(), std::size_t{1});

    copy();
    CHECK_EQ(calls, 1);

    copy.reset();
    CHECK_EQ(registry->size(), std::size_t{0});
}

TEST_CASE(scriptcallback_destroyed_registry_leaves_handle_invalid_and_safe) {
    scripting::ScriptCallback<void()> cb;
    int calls = 0;
    {
        auto registry = std::make_shared<ScriptCallbackRegistry>();
        cb = registry->own<void()>([&] { ++calls; });
        cb();
        CHECK_EQ(calls, 1);
    }

    CHECK(!cb.valid());
    cb(); // must not touch freed memory
    CHECK_EQ(calls, 1);
}

TEST_CASE(scriptcallback_reassigning_drops_the_previous_entry) {
    auto registry = std::make_shared<ScriptCallbackRegistry>();
    std::string order;

    auto cb = registry->own<void()>([&] { order += "old"; });
    CHECK_EQ(registry->size(), std::size_t{1});

    cb = registry->own<void()>([&] { order += "new"; });
    CHECK_EQ(registry->size(), std::size_t{1}); // old entry released by assignment

    cb();
    CHECK_EQ(order, std::string("new"));
}

TEST_CASE(scriptcallback_value_signature_returns_default_when_invalid) {
    auto registry = std::make_shared<ScriptCallbackRegistry>();
    auto tick = registry->own<bool(float)>([](float dt) { return dt > 0.f; });

    CHECK(tick(0.5f));
    CHECK(!tick(0.f));

    registry->invalidateAll();

    // A dead value-returning handle must look "finished", not crash.
    CHECK(!tick(0.5f));
}

TEST_CASE(scriptcallback_invalidate_all_is_idempotent) {
    auto registry = std::make_shared<ScriptCallbackRegistry>();
    // Handles must stay alive: the registry releases an entry when its last handle dies.
    auto first = registry->own<void()>([] {});
    auto second = registry->own<void()>([] {});
    CHECK_EQ(registry->size(), std::size_t{2});

    registry->invalidateAll();
    registry->invalidateAll();
    CHECK(registry->empty());
    CHECK(!first.valid());
    CHECK(!second.valid());
}
