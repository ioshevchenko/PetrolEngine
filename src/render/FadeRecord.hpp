#pragma once

// Animation weight fade record. Every crossfade weight in the animator (segment fades, controller
// fade-in / fade-out, modifier blend) is one of these records, updated once per animator evaluation.
// Field layout: {type, dur, elapsed, current, start, target}.
namespace render {

struct FadeRecord {
    enum Curve : int { Linear = 0, Smoothstep = 1 };

    int type = Smoothstep;
    float dur = 0.f;
    float elapsed = 0.f;
    float current = 0.f;
    float start = 0.f;
    float target = 0.f;

    // A record at rest holding `value`.
    static FadeRecord at(float value, int curve = Smoothstep) {
        FadeRecord r;
        r.type = curve;
        r.current = r.start = r.target = value;
        return r;
    }

    [[nodiscard]] bool active() const { return dur != 0.f; }

    // The weight curve applied to a normalized time t in [0,1).
    [[nodiscard]] static float shape(float t, int curve = Smoothstep) {
        return curve == Smoothstep ? (3.f - t * 2.f) * (t * t) : t;
    }

    // Update: advance `elapsed`; while inside the window interpolate start->target with the
    // (optionally smoothstepped) normalized time; on reaching the end snap to the target and go idle.
    void update(float dt) {
        if (dur == 0.f) return;
        elapsed += dt;
        if (elapsed < dur) {
            const float t = shape(elapsed / dur, type);
            current = (1.f - t) * start + t * target;
        } else {
            current = start = target;
            dur = 0.f;
            elapsed = 0.f;
        }
    }

    // "Start a fade" rule: a request is only taken if it changes the destination or would
    // finish no later than the fade already running toward that destination — a new fade NEVER
    // extends a running one. A zero duration snaps immediately. Returns true when the request was
    // accepted.
    bool startTo(float newTarget, float newDur) {
        if (target != newTarget || newDur <= dur - elapsed) {
            start = current;
            target = newTarget;
            dur = newDur;
            elapsed = 0.f;
            if (newDur == 0.f) current = start = newTarget;
            return true;
        }
        return false;
    }
};

} // namespace render
