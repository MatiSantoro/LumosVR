#pragma once
#include "spatial.h"

struct SceneGesture {
    bool running = false, latched = false, ready = false, freed = false;
    float since = -1, preview = -1;
    std::vector<int> colors;

    // A closed hand held like a microphone, just below the eyes. Curl covers a fist
    // that hand tracking reads as a pinch.
    static bool atMouth(const Hand& hand, V head) {
        V grip = hand.pos + hand.knuckles * .05f;
        return hand.valid && (hand.fist || hand.curl > .55f) && (grip - (head - V{0, .11f, 0})).length() < .18f;
    }

    bool start(float t, const Hands& pair, V head, bool allowed) {
        const auto& other = pair.secondary();
        if (!atMouth(other, head)) {
            since = -1;
            if (other.valid) latched = false;
            return false;
        }
        if (!allowed || running || latched) {
            since = -1;
            return false;
        }
        if (since < 0) since = t;
        if (t - since < .15f) return false;
        latched = true;
        return true;
    }

    static bool available(const Light& l) {
        return l.placed && l.colorable && !l.hidden && l.rgb >= 0;
    }
    enum Choice { Wait, Confirm, Cancel };
    Choice choose(float t, const Hands& pair, V head, const std::vector<Light>& lights) {
        const auto& main = pair.primary();
        const auto& other = pair.secondary();
        if (other.valid && !atMouth(other, head)) {
            if (other.open) freed = true;
            if (other.pinch && freed) return Cancel;
        }
        if (preview < 0) return Wait;
        if (t - preview > 12 || colors.size() != lights.size()) return Cancel;
        for (size_t i = 0; i < colors.size(); ++i)
            if (colors[i] && !available(lights[i])) return Cancel;
        if (!main.valid || main.fist) ready = false;
        else if (!main.pinch && t - preview >= .30f) ready = true;
        else if (main.pinch && ready) return Confirm;
        return Wait;
    }
};

// Hold the L to open the loupe, then close it into a pinch to take the color.
struct DropperGesture {
    enum Step { None, Sampling, Capture, Cancel };
    bool active = false;
    float since = -1, lost = -1;

    Step step(float t, const Hand& hand, bool available, bool colorReady) {
        if (!available) {
            Step result = active ? Cancel : None;
            *this = {};
            return result;
        }
        if (!active) {
            if (!hand.lshape) since = -1;
            else if (since < 0) since = t;
            if (since < 0 || t - since < .28f) return None;
            active = true;
        }
        if (hand.pinch && colorReady) {
            *this = {};
            return Capture;
        }
        // The fingers pass through other shapes on the way to the pinch.
        if (hand.lshape || hand.pinch) lost = -1;
        else if (lost < 0) lost = t;
        else if (t - lost > .6f) {
            *this = {};
            return Cancel;
        }
        return Sampling;
    }
};
