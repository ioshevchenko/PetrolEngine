// Fade record arithmetic: smoothstep update and start rules. Expected numbers follow the
// documented fade formulas.
#include "test_main.hpp"
#include "render/FadeRecord.hpp"

#include <cmath>

using render::FadeRecord;

namespace {
    bool near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }
}

TEST_CASE(fade_smoothstep_values_inside_a_one_second_window) {
    FadeRecord r = FadeRecord::at(0.f);
    CHECK(r.startTo(1.f, 1.f));
    r.update(0.25f);
    CHECK(near(r.current, 0.15625f));   // t^2 (3 - 2t) at 0.25
    r.update(0.25f);
    CHECK(near(r.current, 0.5f));
    r.update(0.25f);
    CHECK(near(r.current, 0.84375f));
    CHECK(r.active());
}

TEST_CASE(fade_reaching_the_end_snaps_to_target_and_goes_idle) {
    FadeRecord r = FadeRecord::at(0.f);
    r.startTo(1.f, 0.5f);
    r.update(0.6f);
    CHECK(r.current == 1.f);
    CHECK(r.start == 1.f);
    CHECK(!r.active());
    CHECK(r.elapsed == 0.f);
}

TEST_CASE(fade_linear_type_interpolates_linearly) {
    FadeRecord r = FadeRecord::at(1.f, FadeRecord::Linear);
    r.startTo(0.f, 2.f);
    r.update(0.5f);
    CHECK(near(r.current, 0.75f));
}

TEST_CASE(fade_zero_duration_request_snaps_immediately) {
    FadeRecord r = FadeRecord::at(0.f);
    CHECK(r.startTo(1.f, 0.f));
    CHECK(r.current == 1.f);
    CHECK(!r.active());
}

TEST_CASE(fade_never_extends_a_running_fade_toward_the_same_target) {
    FadeRecord r = FadeRecord::at(0.f);
    r.startTo(1.f, 1.f);
    r.update(0.5f);
    // 0.5 s remain; a 2 s request toward the same target is ignored...
    CHECK(!r.startTo(1.f, 2.f));
    CHECK(r.dur == 1.f);
    CHECK(near(r.elapsed, 0.5f));
    // ...a shorter one restarts from the current weight.
    CHECK(r.startTo(1.f, 0.25f));
    CHECK(near(r.start, 0.5f));
    r.update(0.25f);
    CHECK(r.current == 1.f);
}

TEST_CASE(fade_reversing_direction_always_restarts_from_current_weight) {
    FadeRecord r = FadeRecord::at(0.f);
    r.startTo(1.f, 1.f);
    r.update(0.5f);                       // current 0.5
    CHECK(r.startTo(0.f, 10.f));          // different target: taken even though longer
    CHECK(near(r.start, 0.5f));
    r.update(5.f);
    CHECK(near(r.current, 0.25f));        // smoothstep(0.5) = 0.5 -> lerp(0.5, 0, 0.5)
}

TEST_CASE(fade_request_for_the_value_already_held_is_a_no_op) {
    FadeRecord r = FadeRecord::at(1.f);
    CHECK(!r.startTo(1.f, 0.3f));         // idle at target: remaining 0 < 0.3
    CHECK(!r.active());
    CHECK(r.current == 1.f);
}
