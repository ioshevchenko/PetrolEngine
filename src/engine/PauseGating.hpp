#pragma once

namespace core {

    // Which delta each half of the frame gets while Application:set_pause(true) is in effect.
    //
    // The original frame loop splits into a paused and an unpaused branch around the Application
    // pause flag:
    //
    //   unpaused: all three frame timers advanced, then the scene/world update with
    //             the timer's delta, then update/end_update.
    //   paused:   the two pausable timers are stopped and only the third keeps ticking,
    //             then — and this is the part that matters here — the SAME scene/world update
    //             is still called, with a zero delta, then paused_update/paused_end_update.
    //
    // So the original does not skip the world on a paused frame; it runs it with zero elapsed time.
    // That distinction is load-bearing: the pass still re-evaluates poses, keyframed-body transforms
    // and link/attachment chains (so a unit spawned or re-posed by a paused_update callback is
    // visible), it just advances no animation or physics time. Skipping the call instead would
    // freeze that bookkeeping too; passing the render delta — which is what we did before — let
    // animations and the physics step run straight through the pause.
    //
    // The GUI is deliberately NOT gated: in the original, workspace animations are driven past the
    // pause branch on the unpausable timer, which is what keeps menu and HUD animation alive while
    // the simulation is frozen.
    [[nodiscard]] constexpr float simulationDelta(float renderDt, bool paused) {
        return paused ? 0.0f : renderDt;
    }

    // The GUI delta is the raw frame delta whether or not the simulation is paused.
    [[nodiscard]] constexpr float guiDelta(float renderDt, bool /*paused*/) {
        return renderDt;
    }

}
