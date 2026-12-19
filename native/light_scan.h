#pragma once
#include "spatial.h"

// The headset sight line is independent of finger movement during a pinch.
struct LightScan {
    enum Phase { First, Second, Preview, Saving };
    Phase phase = First;
    int index = -1;
    V origin, direction, point;
    float holdSince = -1, skipSince = -1, readyAt = 0, retryUntil = 0;
    bool ready = false, canSkip = false;

    bool active() const { return index >= 0; }

    bool advance(float t, const std::vector<Light>& lights) {
        int next = index + 1;
        while (next < (int)lights.size() && lights[next].hidden) ++next;
        *this = {};
        if (next >= (int)lights.size()) return false;
        index = next;
        readyAt = t + .45f;
        return true;
    }
    static bool held(float t, const Hand& hand, float& since) {
        if (!hand.valid || !hand.fist) since = -1;
        else if (since < 0) since = t;
        return since >= 0 && t - since >= .65f;
    }
    bool skip(float t, const Hand& other) {
        if (other.valid && !other.fist) canSkip = true;
        return canSkip && held(t, other, skipSince);
    }
    float baseline(V head) const {
        return (head - origin).cross(direction).length();
    }
    // Midpoint of the shortest segment between two forward sight lines.
    bool triangulate(V head, V forward) {
        V offset = head - origin;
        float dot = direction.dot(forward);
        float denom = 1 - dot * dot;
        if (baseline(head) < .35f || denom < .0076f) return false;
        float a = (offset.dot(direction) - dot * offset.dot(forward)) / denom;
        float b = a * dot - offset.dot(forward);
        if (a < .35f || b < .35f || a > 15 || b > 15) return false;
        V p = origin + direction * a, q = head + forward * b;
        if ((p - q).length() > std::clamp(.025f * std::min(a, b), .04f, .14f))
            return false;
        point = mix(p, q, .5f);
        return true;
    }
    // Return true only on an explicit third pinch confirming a preview.
    bool step(float t, const Hand& hand, V head, V forward) {
        if (!active() || phase == Saving || !hand.valid || hand.fist || t < readyAt) {
            ready = false;
            return false;
        }
        if (!hand.pinch) {
            ready = true;
            return false;
        }
        if (!ready) return false;
        ready = false;
        readyAt = t + .28f;
        if (phase == First) {
            origin = head;
            direction = forward.unit();
            phase = Second;
        } else if (phase == Second) {
            if (baseline(head) < .35f) return false;
            if (triangulate(head, forward.unit())) phase = Preview;
            else retryUntil = t + 2;
        } else if (phase == Preview) {
            phase = Saving;
            return true;
        }
        return false;
    }
};
