#pragma once

namespace render {

// Neutral per-instance playback behaviour options. Defaults preserve the primary target's
// behaviour; alternate clocks or length-accounting rules are opted into explicitly by the caller
// rather than inferred from asset format or process-wide global state.
struct AnimationBehaviorOptions {
    // How a state's time-in-state clock accumulates while it is current.
    enum class StateClock {
        WallDelta,         // elapsed += dt (default)
        SpeedScaledDelta,  // elapsed += speed * dt
    };
    StateClock stateClock = StateClock::WallDelta;

    // When true, <anim state_length_contrib="false"> members are excluded from a mix state's
    // blended duration and mix-rate sums. When false (default), every weighted member contributes.
    bool honorStateLengthContrib = false;
};

} // namespace render
