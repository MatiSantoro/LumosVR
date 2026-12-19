#pragma once
#include "spatial.h"

struct Stretch {
    V center, end, origin;
    float started = 0;
    float tension = 0, last = -1, full = -1;
    bool absorbing = false, active = false, ready = false;
    float radius() const {
        return (absorbing ? 0.f : .021f) + (absorbing ? .15f : .129f) * (1 - (1 - tension) * (1 - tension));
    }
    static bool lit(const Light& lamp) { return lamp.placed && !lamp.hidden && lamp.rgb > 0; }
    static bool eligible(const Light& lamp) {
        return lamp.placed && !lamp.hidden && lamp.colorable && lamp.rgb != -2;
    }
    bool step(float t, const Hand& primary, const Hand& secondary, V anchor, bool allowed, bool empty) {
        origin = anchor;
        bool tracked = primary.valid && secondary.valid;
        bool start =
            ready && tracked && allowed && secondary.pinch && (secondary.tip - origin).length() < .075f;
        ready = tracked && !secondary.pinch;
        if (!tracked || !secondary.pinch || !allowed) {
            active = false;
            full = -1;
            return false;
        }
        if (!active && start) {
            active = true;
            absorbing = empty;
            started = t;
            last = t;
            tension = 0;
            end = center = origin;
        }
        if (!active)
            return false;
        float dt = t - last;
        last = t;
        end = mix(end, secondary.tip, 1 - expf(-dt * 38));
        center = mix(origin, end, .5f);
        float span = (end - origin).length();
        float slack = absorbing ? .075f : .045f;
        float goal = std::clamp((span - slack) / (Config::stretchDistance - slack), 0.f, 1.f);
        tension += (goal - tension) * (1 - expf(-dt * 22));
        if (span < Config::stretchDistance || tension < .96f)
            full = -1;
        else if (full < 0)
            full = t;
        else if (t - full >= .055f) {
            active = false;
            full = -1;
            return true;
        }
        return false;
    }
};
