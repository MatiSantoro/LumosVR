#pragma once
#include "fireflies.h"
#include "fusion.h"
#include "stretch.h"

struct Gesture {
    enum Phase { Idle, Pull, Held, Armed };
    Phase phase = Idle;
    int target = -1, held = 0;
    float since = 0, lastAim = 0, lost = -1;
    V start;
    float attraction = 0, holdStart = 0;
    bool waitForOpen = false;
    Palette palette;
    PalmLight orb;
    PalmLight fusionOrb;
    ColorFusion fusion;
    bool waitForPaletteReset = false;
    Stretch stretch;
    float pickedAt = -1;
    V pickedFrom;
    bool gripping = false;
    float flickStart = -1;
    V flickHand;
    struct Dimmer {
        int lamp = -1, initial = 0, value = 0, sent = 0;
        float since = 0, last = -1, turn = 0;  // radians turned since the pinch
        float position = 0;  // unrounded level, held inside the range
        bool active = false;
        V at;  // where the pinch began, so the gauge does not ride along with the hand
        V axis, palm;  // the knob's axis and the palm direction on the previous frame
    } dimmer;
    struct Brush {
        float since = -1, entered = 0;
        int lamp = -1;
        std::vector<bool> painted;
        bool active(float t) const { return since >= 0 && t - since >= .38f; }
    } brush;
    bool pinching = false;
    void reset() { *this = {}; }
    void pickSample(float t, const Hand& hand, V head, V source, int rgb) {
        reset();
        phase = Held;
        held = rgb;
        pickedFrom = source;
        since = pickedAt = t;
        orb.caught = true;
        orb.step(t, hand, head);
    }
    void cancelCatch() {
        reset();
        // Do not send repeated off commands while the same fist stays closed.
        waitForOpen = true;
    }

    static bool aligned(float dot, float threshold) {
        return dot >= threshold - (1.f - threshold) * (Config::aimTolerance - 1.f);
    }

    static float rayRadius(float distance, bool sticky) {
        return std::clamp(.08f + Config::aimRayGrowth * distance,
                          Config::aimRayMinRadius, Config::aimRayMaxRadius) + (sticky ? .04f : 0.f);
    }

    int choose(const Hand& h, V head, V forward, const std::vector<Light>& lights, bool giving,
               bool painting = false) const {
        if (giving && !painting && !h.fist && h.open && target >= 0)
            return target;
        // Keep the same knuckle direction as the fingers curl into a fist.
        bool knuckles = (!giving || h.fist || painting) && h.knuckles.length() > .8f;
        if ((!giving || painting) && !knuckles)
            return -1;
        V pointer = knuckles ? h.knuckles : h.ray;
        V origin = knuckles ? h.pos : h.origin;
        if (pointer.length() > .8f) {
            int best = -1;
            float score = 1e9f;
            for (int i = 0; i < (int)lights.size(); i++) {
                const auto& lamp = lights[i];
                if (lamp.hidden || !lamp.placed || lamp.rgb == -2 || (!giving && lamp.rgb <= 0) ||
                    (painting && (!lamp.colorable || lamp.rgb < 0)))
                    continue;
                V delta=lamp.pos-origin;
                float along=delta.dot(pointer);
                if (along <= 0) continue;
                float miss=(delta-pointer*along).length();
                float radius=rayRadius(along, i == target);
                if (miss > radius) continue;
                float rank=miss/radius+along*.001f-(i==target?.12f:0.f);
                if (rank < score) { score=rank; best=i; }
            }
            return best;
        }
        int best = -1, central = -1, nearby = 0;
        float score = -1;
        for (int i = 0; i < (int)lights.size(); i++) {
            auto& lamp = lights[i];
            if (lamp.hidden || !lamp.placed || lamp.rgb == -2)
                continue;
            V fromHead = (lamp.pos - head).unit(), fromPalm = (lamp.pos - h.pos).unit();
            float palm = h.normal.dot(fromPalm), look = forward.dot(fromHead);
            if (look > .82f) {
                nearby++;
                if (look > .91f && fromHead.dot((h.pos - head).unit()) > .63f)
                    central = i;
            }
            bool sticky = i == target;
            float threshold = sticky ? .82f : .893f;
            if (look < .46f || !aligned(palm, threshold))
                continue;
            float rank = palm * .72f + look * .28f;
            if (sticky)
                rank += .027f;
            if (rank > score) {
                score = rank;
                best = i;
            }
        }
        if (best >= 0 || nearby != 1 || central < 0)
            return best;
        // Allow a wider angle only when one light is near the center of the view.
        V direction = (lights[central].pos - h.pos).unit();
        float push = (h.pos - start).dot(direction);
        float palm = h.normal.dot(direction);
        return aligned(palm, .42f) || (push > .075f && aligned(palm, .03f)) ? central : -1;
    }
    void arm(float t, const Hand& h) {
        phase = Armed;
        since = t;
        start = h.pos;
        gripping = h.fist;
    }
    Action attract(float t, const Hand& h, V head, V forward, const std::vector<Light>& lights) {
        int next = h.valid && !h.pinch && !palette.nearby
                       ? choose(h, head, forward, lights, false) : -1;
        if (next != target) {
            target = next;
            since = t;
            phase = Idle;
        }
        if (target < 0 || !h.fist) {
            phase = Idle;
            return {};
        }
        if (phase != Pull) {
            phase = Pull;
            holdStart = t;
        }
        orb.gathering.color = lights[target].rgb;
        float elapsed = t - holdStart;
        if (elapsed < Config::pullHoldSeconds) {
            attraction = smooth(elapsed / Config::pullHoldSeconds);
            return {};
        }

        int index = target;
        held = lights[index].rgb;
        phase = Held;
        target = -1;
        since = pickedAt = t;
        waitForOpen = true;
        orb.caught = true;
        orb.openness = 0;
        orb.step(t, h, head);
        pickedFrom = orb.pos;
        return {index, 0};
    }
    void gather(float t, const Hand& hand, V head, const Flight& flight) {
        auto& light = orb.gathering;
        if (!light.color)
            return;
        float goal = 0;
        if (!held) {
            if (hand.valid)
                orb.step(t, hand, head);
            if (phase == Pull)
                goal = .10f + .30f * attraction;
        } else if (flight.failedAt < 0) {
            float u = flight.progress(t);
            if (u >= 1) {
                light.land((u - 1) * Flight::pullDuration);
                return;
            }
            float wave = smooth((t - since) / Flight::pullDuration);
            goal = .40f + .20f * wave + .40f * smooth(u);
        }
        light.step(t, goal);
    }
    Action step(float t, const Hands& hands, V head, V forward, const std::vector<Light>& lights,
                bool receiving = false) {
        const auto& h = hands.primary();
        bool beginPinch = h.valid && h.pinch && !pinching;
        pinching = h.valid && h.pinch;
        if (!h.valid || !h.pinch || h.fist || hands.secondary().pinch || fusion.holding())
            brush = {};
        if (receiving || waitForOpen) {
            palette.step(t, h, hands.secondary(), head, false, hands.mirror());
            if (h.valid) {
                lost = -1;
                if (held)
                    orb.step(t, h, head);
                // The capture fist cannot arm a throw, even after a delayed Hue reply.
                if (!receiving && waitForOpen && h.open && !h.fist && !h.pinch) {
                    waitForOpen = false;
                    if (held) {
                        pickedAt = t;
                        pickedFrom = orb.pos;
                        flickStart = -1;
                    }
                }
            } else if (lost < 0)
                lost = t;
            else if (t - lost > 3)
                reset();
            return {};
        }
        bool stretching = stretch.active;
        bool canShed = phase == Held && held && !palette.nearby && !stretching && h.valid && h.open &&
                       !h.pinch && !hands.secondary().pinch && orb.openness > .75f && t - pickedAt > .3f &&
                       lost < 0;
        if (!canShed) {
            flickStart = -1;
        } else {
            float dt = t - orb.last;
            float travel = (h.pos - flickHand).length();
            if (flickStart < 0 || dt > .04f || t - flickStart > .12f || travel < (t - flickStart) * 1.25f ||
                travel > .23f) {
                flickStart = t;
                flickHand = h.pos;
            } else if (t - flickStart >= .04f && travel > .105f && travel > 1.75f * (t - flickStart)) {
                Action shed{Action::Shed, held, orb.pos};
                reset();
                return shed;
            }
        }
        bool empty = phase == Idle && !held;
        bool allowed = empty ? (stretching || (h.open && !h.pinch)) &&
                                   std::any_of(lights.begin(), lights.end(), Stretch::lit)
                             : phase == Held && held && (stretching || (h.open && orb.openness > .5f)) &&
                                   std::any_of(lights.begin(), lights.end(), Stretch::eligible);
        if (allowed && h.valid && held)
            orb.step(t, h, head);
        V anchor = empty ? h.pos + h.normal * .035f : orb.pos;
        if (stretch.step(t, h, hands.secondary(), anchor, allowed, empty)) {
            Action burst{Action::Burst, empty ? blackHole : held, stretch.center,
                         empty ? stretch.started : t};
            reset();
            return burst;
        }
        if (stretch.active || stretching) {
            orb.gathering = {};
            target = -1;
            attraction = 0;
            palette.step(t, h, hands.secondary(), head, false, hands.mirror());
            if (held && stretching && !stretch.active) {
                pickedAt = t;
                pickedFrom = stretch.center;
            }
            return {};
        }
        attraction = 0;
        // Once the second orb is held, keep the palette tucked away so it
        // cannot pop back up as the hands approach for fusion.
        const Hand& paletteHand = hands.secondary();
        if (waitForPaletteReset &&
            (!paletteHand.valid || !paletteHand.open ||
             std::max(paletteHand.facing(head), paletteHand.normal.y) <= .24f))
            waitForPaletteReset = false;
        int pick = palette.step(t, h, paletteHand, head,
                                phase != Armed && !fusion.holding() && !waitForPaletteReset, hands.mirror());
        if (pick >= 0) {
            dimmer = {};
            brush = {};
            if (held) {
                fusion.secondaryColor = colors[pick];
                fusionOrb = {};
                if (hands.secondary().valid)
                    fusionOrb.step(t, hands.secondary(), head);
            } else {
                held = colors[pick];
                pickedFrom = palette.position[pick];
                pickedAt = t;
                target = -1;
                lost = -1;
                orb = {};
                arm(t, h);
                orb.step(t, h, head);
            }
            return {};
        }

        if (held && fusion.holding()) {
            const Hand& other = hands.secondary();
            if (other.valid)
                fusionOrb.step(t, other, head);
            int mixed = 0;
            bool merged=fusion.step(t, held, h, other, orb.pos, fusionOrb.pos, Config::fusionDistance,
                                    Config::fusionPreviewSeconds, Config::fusionAnimationSeconds, mixed);
            if (merged) {
                held = mixed;
                fusion.reset();
                fusionOrb = {};
                waitForPaletteReset = true;
                pickedAt = t;
                pickedFrom = orb.pos;
                orb = {};
                orb.step(t, h, head);
            } else if (fusion.merging) {
                if (h.valid) orb.step(t, h, head);
                return {};
            }
        }

        if (phase == Idle && beginPinch && !palette.nearby) {
            int i = target >= 0 ? target : choose(h, head, forward, lights, false);
            if (i >= 0 && Stretch::lit(lights[i]) && lights[i].level > 0) {
                int level = lights[i].level;
                dimmer = {i, level, level, level, t};
                dimmer.at = h.tip;
                dimmer.axis = (h.knuckles.length() > .8f ? h.knuckles : h.ray).unit();
                dimmer.palm = h.normal;
                target = -1;
            }
        }
        if (dimmer.lamp >= 0) {
            int i = dimmer.lamp;
            if (!h.valid || h.fist || palette.nearby || !Stretch::lit(lights[i]) || held) {
                dimmer = {};
            } else if (!h.pinch) {
                auto d = dimmer;
                dimmer = {};
                if (d.active && d.value != d.sent)
                    return {Action::Dim, d.value, {}, 0, i};
            } else {
                // Roll around the forearm, summed per frame so it never wraps around.
                V before = dimmer.palm - dimmer.axis * dimmer.palm.dot(dimmer.axis);
                V now = h.normal - dimmer.axis * h.normal.dot(dimmer.axis);
                float step = 0;
                if (before.length() > .3f && now.length() > .3f)
                    step = atan2f(before.cross(now).dot(dimmer.axis), before.dot(now));
                dimmer.turn += step;
                dimmer.palm = h.normal;
                constexpr float still = .14f;  // 8 degrees of tremor
                constexpr float perRadian = 95;  // about 60 degrees covers the whole range
                if (dimmer.active) {
                    dimmer.position += step * perRadian;
                } else if (t - dimmer.since >= .22f && fabsf(dimmer.turn) > still) {
                    dimmer.active = true;
                    dimmer.position = dimmer.initial + copysignf(fabsf(dimmer.turn) - still, dimmer.turn) * perRadian;
                }
                if (dimmer.active) {
                    // Clamping what accumulates lets a reversed turn act immediately at either end.
                    dimmer.position = std::clamp(dimmer.position, 1.f, 100.f);
                    dimmer.value = int(roundf(dimmer.position));
                    if (t - dimmer.last >= .15f && std::abs(dimmer.sent - dimmer.value) >= 2) {
                        dimmer.last = t;
                        dimmer.sent = dimmer.value;
                        return {Action::Dim, dimmer.value, {}, 0, i};
                    }
                }
                return {};
            }
        }
        if (held && h.valid && !allowed)
            orb.step(t, h, head);
        if (beginPinch && phase == Held && held && !fusion.holding() && !palette.nearby &&
            !hands.secondary().pinch && !h.fist && t - pickedAt > .18f) {
            brush.since = t;
            brush.painted.assign(lights.size(), false);
        }
        if (palette.nearby || brush.painted.size() != lights.size()) brush = {};
        if (brush.since >= 0) {
            int i = choose(h, head, forward, lights, true, true);
            if (i != brush.lamp) {
                brush.entered = t;
                brush.lamp = i;
            }
            if (brush.active(t) && i >= 0 && !brush.painted[i] && t - brush.entered >= .11f) {
                brush.painted[i] = true;
                return {Action::Paint, held, h.tip, 0, i};
            }
            return {};
        }
        if (phase == Idle || phase == Pull)
            return attract(t, h, head, forward, lights);
        if (!h.valid) {
            if (lost < 0)
                lost = t;
            if (t - lost > 3)
                reset();
            else {
                phase = Held;
                target = -1;
                since = t;
            }
            return {};
        }
        lost = -1;
        if (phase == Held) {
            if (h.open && h.pos.y < head.y - .5f && h.normal.y < -.45f) {
                reset();
                return {};
            }
            if (!palette.nearby && h.fist && (pickedAt >= 0 || h.facing(head) > -.3f))
                arm(t, h);
        } else {
            gripping |= h.fist;
            int next = gripping ? choose(h, head, forward, lights, true) : -1;
            // Do not switch targets as the fingers open.
            if (next >= 0 && (!h.open || target < 0)) {
                target = next;
                lastAim = t;
            } else if (target >= 0 &&
                       (t - lastAim > .14f || !lights[target].placed ||
                        lights[target].hidden || lights[target].rgb == -2 || (next >= 0 && next != target))) {
                target = -1;
            }
            if (h.open && !h.pinch && !h.fist) {
                if (gripping && target >= 0 && t - since > .065f) {
                    Action command{target, held};
                    reset();
                    return command;
                }
                if (gripping || t - since > .20f) {
                    phase = Held;
                    target = -1;
                }
            }
        }
        return {};
    }
};
