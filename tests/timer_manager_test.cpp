#include "test_main.hpp"
#include "core/Timer/TimerManager.hpp"

#include <memory>

TEST_CASE(timer_manager_neutral_clocks_apply_ramp_only_to_scaled) {
    auto& manager = *core::TimerManager::instance();
    auto& realtime = manager.realtime();
    auto& scaled = manager.scaled();
    realtime.reset();
    scaled.reset();
    scaled.play();
    scaled.set_multiplier(1.0f);
    scaled.set_max_step(0.0f);
    scaled.set_min_step(0.0f);
    manager.set_ramp_multiplier(2.5f);

    manager.update(0.2f);
    CHECK(realtime.time() > 0.199 && realtime.time() < 0.201);
    CHECK(scaled.time() > 0.499 && scaled.time() < 0.501);

    const double realtimeBefore = realtime.time();
    const double scaledBefore = scaled.time();
    manager.jump(0.1f);
    CHECK(realtime.time() > realtimeBefore + 0.099 && realtime.time() < realtimeBefore + 0.101);
    CHECK(scaled.time() > scaledBefore + 0.099 && scaled.time() < scaledBefore + 0.101);
    manager.set_ramp_multiplier(1.0f);
}

TEST_CASE(timer_manager_registers_named_timers_and_updates_by_policy) {
    auto& manager = *core::TimerManager::instance();
    auto& unscaled = manager.register_timer(
        "test_unscaled", std::make_unique<core::Timer>(), core::TimerUpdatePolicy::Unscaled);
    auto& ramped = manager.register_timer(
        "test_ramped", std::make_unique<core::ChildTimer>(), core::TimerUpdatePolicy::Ramped);
    auto* custom = manager.make_timer("test_custom");
    CHECK(custom != nullptr);
    CHECK(manager.timer("test_unscaled") == &unscaled);
    CHECK(manager.timer("test_ramped") == &ramped);
    CHECK(manager.timer("test_custom") == custom);
    CHECK(manager.timer("test_missing") == nullptr);

    unscaled.reset();
    ramped.reset();
    custom->reset();
    custom->play();
    custom->set_multiplier(1.0f);
    custom->set_max_step(0.0f);
    custom->set_min_step(0.0f);
    manager.set_ramp_multiplier(4.0f);

    manager.update(0.1f);
    CHECK(unscaled.time() > 0.099 && unscaled.time() < 0.101);
    CHECK(ramped.time() > 0.399 && ramped.time() < 0.401);
    CHECK(custom->time() > 0.399 && custom->time() < 0.401);

    const double before = ramped.time();
    manager.jump(0.1f);
    CHECK(ramped.time() > before + 0.099 && ramped.time() < before + 0.101);
    manager.set_ramp_multiplier(1.0f);
}

TEST_CASE(timer_manager_duplicate_named_registration_keeps_existing_timer) {
    auto& manager = *core::TimerManager::instance();
    auto& first = manager.register_timer(
        "test_duplicate", std::make_unique<core::Timer>(), core::TimerUpdatePolicy::Unscaled);
    auto& second = manager.register_timer(
        "test_duplicate", std::make_unique<core::Timer>(), core::TimerUpdatePolicy::Ramped);
    CHECK(&first == &second);
}
