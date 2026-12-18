#include "test_main.hpp"

#include "core/Diagnostics/FrameProfiler.hpp"

#include <chrono>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
    using core::diag::FrameProfiler;
    using core::diag::FrameSnapshot;
    using core::diag::ProfileSectionSnapshot;

    const ProfileSectionSnapshot* findSection(const FrameSnapshot& snapshot, std::string_view name) {
        for (const auto& section : snapshot.sections)
            if (section.name == name) return &section;
        return nullptr;
    }

    bool near(double a, double b, double epsilon = 1e-6) {
        return std::fabs(a - b) <= epsilon;
    }

    void resetProfiler() {
        auto& profiler = FrameProfiler::instance();
        profiler.setEnabled(true);
        profiler.reset();
    }
}

TEST_CASE(frame_profiler_scopes_inclusive) {
    auto& profiler = FrameProfiler::instance();
    resetProfiler();

    {
        const auto id = profiler.zoneId("scope_direct", "test");
        CHECK(id != core::diag::InvalidZoneId);
        CHECK_EQ(profiler.zoneId("scope_direct", "other"), id);
    }

    profiler.beginFrame();
    {
        PETROL_PROFILE_SCOPE("scope_parent");
        {
            PETROL_PROFILE_SCOPE("scope_child");
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    profiler.endFrame();

    const auto snapshot = profiler.snapshot();
    const auto* parent = findSection(snapshot, "scope_parent");
    const auto* child = findSection(snapshot, "scope_child");
    CHECK(parent != nullptr);
    CHECK(child != nullptr);
    if (parent && child) {
        CHECK(parent->lastMs > 0.0);
        CHECK(child->lastMs > 0.0);
        CHECK(parent->lastMs >= child->lastMs);
        CHECK_EQ(parent->calls, uint32_t{1});
        CHECK_EQ(child->calls, uint32_t{1});
    }
    CHECK(snapshot.frameLastMs >= 0.0);
    CHECK(std::isfinite(snapshot.frameLastMs));
}

TEST_CASE(frame_profiler_last_avg_max_calls) {
    auto& profiler = FrameProfiler::instance();
    resetProfiler();

    profiler.beginFrame();
    profiler.record("work", 1.0, 2);
    profiler.record("work", 3.0, 1);
    profiler.endFrame();
    {
        const auto snapshot = profiler.snapshot();
        const auto* work = findSection(snapshot, "work");
        CHECK(work != nullptr);
        if (work) {
            CHECK(near(work->lastMs, 4.0));
            CHECK(near(work->avgMs, 4.0));
            CHECK(near(work->maxMs, 4.0));
            CHECK_EQ(work->calls, uint32_t{3});
        }
    }

    profiler.beginFrame();
    profiler.record("work", 8.0, 2);
    profiler.endFrame();
    {
        const auto snapshot = profiler.snapshot();
        const auto* work = findSection(snapshot, "work");
        CHECK(work != nullptr);
        if (work) {
            CHECK(near(work->lastMs, 8.0));
            CHECK(near(work->avgMs, 6.0));
            CHECK(near(work->maxMs, 8.0));
            CHECK_EQ(work->calls, uint32_t{2});
        }
        CHECK(snapshot.frameAvgMs > 0.0);
        CHECK(snapshot.frameAvgMs <= snapshot.frameMaxMs);
        CHECK(snapshot.frameLastMs <= snapshot.frameMaxMs);
    }

    profiler.beginFrame();
    profiler.endFrame();
    {
        const auto snapshot = profiler.snapshot();
        const auto* work = findSection(snapshot, "work");
        CHECK(work != nullptr);
        if (work) {
            CHECK(near(work->lastMs, 0.0));
            CHECK(near(work->avgMs, 4.0));
            CHECK(near(work->maxMs, 8.0));
            CHECK_EQ(work->calls, uint32_t{0});
        }
    }
}

TEST_CASE(frame_profiler_record_and_counter) {
    auto& profiler = FrameProfiler::instance();
    resetProfiler();

    profiler.setCounter("draw_calls", 123.0);
    profiler.setCounter("fps", 59.5);
    CHECK(near(profiler.counterValue("draw_calls"), 123.0));
    CHECK(near(profiler.counterValue("fps"), 59.5));
    CHECK(near(profiler.counterValue("missing"), 0.0));

    profiler.beginFrame();
    profiler.record("gpu_pass", 1.25, 4);
    profiler.setCounter("draw_calls", 321.0);
    profiler.endFrame();

    const auto snapshot = profiler.snapshot();
    const auto* pass = findSection(snapshot, "gpu_pass");
    CHECK(pass != nullptr);
    if (pass) {
        CHECK(near(pass->lastMs, 1.25));
        CHECK(near(pass->avgMs, 1.25));
        CHECK(near(pass->maxMs, 1.25));
        CHECK_EQ(pass->calls, uint32_t{4});
    }
    CHECK(near(profiler.counterValue("draw_calls"), 321.0));
}

TEST_CASE(frame_profiler_disabled_is_noop) {
    auto& profiler = FrameProfiler::instance();
    resetProfiler();

    profiler.beginFrame();
    profiler.record("before_disable", 2.0);
    profiler.endFrame();
    const auto before = profiler.snapshot();

    profiler.setEnabled(false);
    CHECK(!profiler.enabled());
    profiler.beginFrame();
    {
        PETROL_PROFILE_SCOPE("disabled_scope");
        profiler.record("disabled_record", 5.0, 3);
    }
    profiler.endFrame();
    const auto during = profiler.snapshot();
    CHECK_EQ(during.frameLastMs, before.frameLastMs);
    CHECK_EQ(during.frameAvgMs, before.frameAvgMs);
    CHECK_EQ(during.frameMaxMs, before.frameMaxMs);
    CHECK_EQ(during.sections.size(), before.sections.size());
    CHECK(findSection(during, "disabled_scope") == nullptr);
    CHECK(findSection(during, "disabled_record") == nullptr);

    profiler.setEnabled(true);
    CHECK(profiler.enabled());
    profiler.beginFrame();
    profiler.record("after_enable", 1.5);
    profiler.endFrame();
    const auto after = profiler.snapshot();
    CHECK(findSection(after, "after_enable") != nullptr);
    CHECK(findSection(after, "disabled_scope") == nullptr);
}

TEST_CASE(frame_profiler_dynamic_many_zones) {
    auto& profiler = FrameProfiler::instance();
    resetProfiler();

    constexpr int kZoneCount = 600;
    std::vector<core::diag::ZoneId> ids;
    ids.reserve(kZoneCount);
    for (int i = 0; i < kZoneCount; ++i) {
        const auto name = "dyn_zone_" + std::to_string(i);
        const auto id = profiler.zoneId(name, "dynamic");
        CHECK(id != core::diag::InvalidZoneId);
        CHECK_EQ(profiler.zoneId(name, "dynamic"), id);
        ids.push_back(id);
    }

    profiler.beginFrame();
    for (int i = 0; i < kZoneCount; ++i)
        profiler.record("dyn_zone_" + std::to_string(i), 0.1 + static_cast<double>(i) * 0.0001);
    profiler.endFrame();

    const auto snapshot = profiler.snapshot();
    CHECK_EQ(snapshot.sections.size(), static_cast<size_t>(kZoneCount));
    const auto* last = findSection(snapshot, "dyn_zone_599");
    CHECK(last != nullptr);
    if (last) {
        CHECK(last->category == "dynamic");
        CHECK(near(last->lastMs, 0.1 + 599.0 * 0.0001, 1e-4));
    }
}

TEST_CASE(frame_profiler_observers) {
    auto& profiler = FrameProfiler::instance();
    resetProfiler();

    int firstCalls = 0;
    int secondCalls = 0;
    FrameSnapshot observed;
    const auto firstId = profiler.addObserver([&](const FrameSnapshot& snapshot) {
        ++firstCalls;
        observed = snapshot;
    });
    const auto secondId = profiler.addObserver([&](const FrameSnapshot&) {
        ++secondCalls;
    });
    CHECK(firstId != 0);
    CHECK(secondId != 0);
    CHECK(firstId != secondId);

    profiler.beginFrame();
    profiler.record("observed_zone", 2.5);
    profiler.endFrame();
    CHECK_EQ(firstCalls, 1);
    CHECK_EQ(secondCalls, 1);
    const auto* observedZone = findSection(observed, "observed_zone");
    CHECK(observedZone != nullptr);
    if (observedZone) CHECK(near(observedZone->lastMs, 2.5));

    profiler.removeObserver(firstId);
    profiler.beginFrame();
    profiler.record("observed_zone", 3.5);
    profiler.endFrame();
    CHECK_EQ(firstCalls, 1);
    CHECK_EQ(secondCalls, 2);

    profiler.removeObserver(secondId);
    profiler.beginFrame();
    profiler.endFrame();
    CHECK_EQ(firstCalls, 1);
    CHECK_EQ(secondCalls, 2);

    int goodCalls = 0;
    const auto throwingId = profiler.addObserver([](const FrameSnapshot&) {
        throw std::runtime_error("observer failure");
    });
    const auto goodId = profiler.addObserver([&](const FrameSnapshot&) {
        ++goodCalls;
    });
    profiler.beginFrame();
    profiler.endFrame();
    CHECK_EQ(goodCalls, 1);
    profiler.removeObserver(throwingId);
    profiler.removeObserver(goodId);
}

TEST_CASE(frame_profiler_reset) {
    auto& profiler = FrameProfiler::instance();
    resetProfiler();

    const auto zoneBefore = profiler.zoneId("reset_zone", "test");
    profiler.setCounter("reset_counter", 7.0);
    profiler.beginFrame();
    profiler.record("reset_zone", 4.0);
    profiler.endFrame();
    CHECK(!profiler.snapshot().sections.empty());

    profiler.reset();
    const auto snapshot = profiler.snapshot();
    CHECK(snapshot.sections.empty());
    CHECK_EQ(snapshot.frameLastMs, 0.0);
    CHECK_EQ(snapshot.frameAvgMs, 0.0);
    CHECK_EQ(snapshot.frameMaxMs, 0.0);
    CHECK_EQ(profiler.counterValue("reset_counter"), 0.0);
    CHECK_EQ(profiler.zoneId("reset_zone", "test"), zoneBefore);
}

TEST_CASE(frame_profiler_overflow_and_history_ring) {
    auto& profiler = FrameProfiler::instance();
    resetProfiler();

    profiler.beginFrame();
    for (int i = 0; i < 100000; ++i)
        profiler.record("overflow_zone", 0.001, 1);
    profiler.endFrame();
    {
        const auto snapshot = profiler.snapshot();
        CHECK(std::isfinite(snapshot.frameLastMs));
        CHECK(snapshot.frameLastMs >= 0.0);
        const auto* overflow = findSection(snapshot, "overflow_zone");
        CHECK(overflow != nullptr);
        if (overflow) {
            CHECK(overflow->calls > 0);
            CHECK(overflow->calls <= 100000);
            CHECK(std::isfinite(overflow->lastMs));
            CHECK(overflow->lastMs > 0.0);
        }
    }

    profiler.beginFrame();
    profiler.record("after_overflow", 1.25);
    profiler.endFrame();
    {
        const auto snapshot = profiler.snapshot();
        const auto* after = findSection(snapshot, "after_overflow");
        CHECK(after != nullptr);
        if (after) CHECK(near(after->lastMs, 1.25));
    }

    resetProfiler();
    for (int frame = 1; frame <= 300; ++frame) {
        profiler.beginFrame();
        profiler.record("history_ring", static_cast<double>(frame));
        profiler.endFrame();
    }
    const auto snapshot = profiler.snapshot();
    const auto* ring = findSection(snapshot, "history_ring");
    CHECK(ring != nullptr);
    if (ring) {
        CHECK(near(ring->lastMs, 300.0));
        CHECK(near(ring->maxMs, 300.0));
        // Window retains the last 180 frames: 121..300 -> avg 210.5.
        CHECK(near(ring->avgMs, 210.5, 1e-6));
    }
}
