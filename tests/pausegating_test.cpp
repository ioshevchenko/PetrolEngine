// The pause split in the frame loop: the world/scene update is still called on a paused frame,
// with dt = 0, while GUI animation keeps the real frame delta. These lock that policy — otherwise
// the simulation would run the full render delta through a pause, so characters would keep
// animating and physics would keep stepping behind a menu.
#include "test_main.hpp"
#include "engine/PauseGating.hpp"
#include "render/StateInstance.hpp"

#include <cmath>
#include <memory>
#include <optional>

using core::guiDelta;
using core::simulationDelta;

TEST_CASE(pause_gating_zeroes_the_simulation_delta_and_leaves_the_gui_delta_alone) {
    CHECK(simulationDelta(0.016f, false) == 0.016f);
    CHECK(simulationDelta(0.016f, true) == 0.0f);

    // The GUI keeps the real frame delta in both branches, otherwise menu/HUD animation would
    // freeze together with the world — the opposite of what the pause menu needs.
    CHECK(guiDelta(0.016f, false) == 0.016f);
    CHECK(guiDelta(0.016f, true) == 0.016f);
}

// Zeroing the delta is only a correct way to pause if a zero advance really is a no-op for
// playback. StateInstance documents advance(0) as "re-evaluate, advance no time"; this pins it,
// because the pause fix in Engine::updateGuiAnimations depends on it.
TEST_CASE(a_zero_advance_does_not_move_animation_time) {
    auto clip = std::make_shared<render::AnimationClip>();
    clip->duration = 2.0f;
    clip->tracks = { { 0xB0FE0020, {{0.f, 0.f, 1.f, 0.f}}, {} } };

    render::MixStateInstance mix;
    mix.configure({ {clip, 0xB0FE0021, "", 1.f, std::nullopt, true, nullptr, false} }, false);
    mix.advance(0.5f);
    const float parked = mix.activeTimeSeconds();

    for (int frame = 0; frame < 10; ++frame)
        mix.advance(simulationDelta(0.016f, /*paused=*/true));

    CHECK(std::fabs(mix.activeTimeSeconds() - parked) < 1e-5f);

    // ...and resuming still moves it, so the gate pauses rather than breaks playback.
    mix.advance(simulationDelta(0.5f, /*paused=*/false));
    CHECK(mix.activeTimeSeconds() > parked + 1e-4f);
}
