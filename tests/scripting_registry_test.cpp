// Phase A of docs/scripting-state-cleanup.md: ScriptRefRegistry is the language-neutral list of
// callbacks that release C++-held script references. ScriptEngine owns it and relies on it running
// before the Lua state is torn down. These tests pin down the registry contract without linking
// sol2/LuaJIT (the .cpp is compiled directly into this test executable).
#include "test_main.hpp"
#include "scripting/ScriptRefRegistry.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    using scripting::ScriptRefRegistry;

    std::string joined(const std::vector<std::string> &events) {
        std::string out;
        for (const std::string &event: events) {
            if (!out.empty()) out += ",";
            out += event;
        }
        return out;
    }
}

TEST_CASE(scriptref_registry_clearall_runs_cleanups_in_registration_order) {
    ScriptRefRegistry registry;
    std::vector<std::string> order;

    registry.add("first", [&order] { order.emplace_back("first"); });
    registry.add("second", [&order] { order.emplace_back("second"); });
    registry.add("third", [&order] { order.emplace_back("third"); });

    CHECK_EQ(registry.size(), std::size_t{3});
    CHECK(!registry.empty());

    registry.clearAll();

    CHECK_EQ(joined(order), std::string("first,second,third"));
    CHECK(registry.empty());
    CHECK_EQ(registry.size(), std::size_t{0});
}

TEST_CASE(scriptref_registry_second_clearall_is_a_noop) {
    ScriptRefRegistry registry;
    int runs = 0;
    registry.add("only", [&runs] { ++runs; });

    registry.clearAll();
    CHECK_EQ(runs, 1);

    registry.clearAll();
    CHECK_EQ(runs, 1);
    CHECK(registry.empty());
}

TEST_CASE(scriptref_registry_add_replaces_callback_in_place) {
    ScriptRefRegistry registry;
    std::vector<std::string> order;
    int oldRuns = 0;

    registry.add("a", [&order] { order.emplace_back("a"); });
    registry.add("b", [&oldRuns, &order] {
        ++oldRuns;
        order.emplace_back("old-b");
    });
    registry.add("c", [&order] { order.emplace_back("c"); });

    // Re-adding an existing name replaces the callback but keeps its original position.
    registry.add("b", [&order] { order.emplace_back("new-b"); });
    CHECK_EQ(registry.size(), std::size_t{3});

    registry.clearAll();

    CHECK_EQ(oldRuns, 0);
    CHECK_EQ(joined(order), std::string("a,new-b,c"));
}

TEST_CASE(scriptref_registry_remove_only_removes_named_cleanup) {
    ScriptRefRegistry registry;
    std::vector<std::string> order;

    registry.add("keep-first", [&order] { order.emplace_back("keep-first"); });
    registry.add("drop", [&order] { order.emplace_back("drop"); });
    registry.add("keep-last", [&order] { order.emplace_back("keep-last"); });

    registry.remove("drop");
    CHECK_EQ(registry.size(), std::size_t{2});

    // Removing an unknown name is a no-op.
    registry.remove("missing");
    CHECK_EQ(registry.size(), std::size_t{2});

    registry.clearAll();
    CHECK_EQ(joined(order), std::string("keep-first,keep-last"));
}

TEST_CASE(scriptref_registry_destructor_runs_pending_cleanups) {
    std::vector<std::string> order;
    {
        ScriptRefRegistry registry;
        registry.add("first", [&order] { order.emplace_back("first"); });
        registry.add("second", [&order] { order.emplace_back("second"); });
        CHECK_EQ(order.size(), std::size_t{0});
    }

    CHECK_EQ(joined(order), std::string("first,second"));
}

TEST_CASE(scriptref_registry_cleanup_exception_does_not_stop_remaining_cleanups) {
    ScriptRefRegistry registry;
    std::vector<std::string> order;

    registry.add("before", [&order] { order.emplace_back("before"); });
    registry.add("throws-std", [] { throw std::runtime_error("boom"); });
    registry.add("throws-unknown", [] { throw 42; });
    registry.add("after", [&order] { order.emplace_back("after"); });

    // The two failures are logged to stderr by the registry; that output is expected.
    registry.clearAll();

    CHECK_EQ(joined(order), std::string("before,after"));
    CHECK(registry.empty());
}

TEST_CASE(scriptref_registry_cleanup_may_add_cleanup_during_clearall) {
    ScriptRefRegistry registry;
    std::vector<std::string> order;

    registry.add("first", [&order] { order.emplace_back("first"); });
    registry.add("adder", [&registry, &order] {
        order.emplace_back("adder");
        registry.add("added", [&order] { order.emplace_back("added"); });
    });
    registry.add("last", [&order] { order.emplace_back("last"); });

    registry.clearAll();

    // The cleanup added mid-iteration must not run in this pass and must not invalidate the
    // detached list being iterated; it stays queued for the next clearAll().
    CHECK_EQ(joined(order), std::string("first,adder,last"));
    CHECK_EQ(registry.size(), std::size_t{1});

    registry.clearAll();
    CHECK_EQ(joined(order), std::string("first,adder,last,added"));
    CHECK(registry.empty());
}
