#pragma once
#include "gesture.h"

struct DoublePinch {
    float down = -1, firstUp = -1;
    bool ready = false;
    bool step(float t, const Hand& hand, bool busy) {
        if (!hand.valid || busy || hand.fist) {
            *this = {};
            return false;
        }
        if (hand.pinch) {
            if (ready) {
                if (firstUp >= 0 && t - firstUp < .045f)
                    firstUp = -1;
                down = t;
                ready = false;
            }
            return false;
        }
        ready = true;
        if (down < 0)
            return false;
        float duration = t - down;
        bool second = firstUp >= 0 && down - firstUp <= .42f;
        down = -1;
        if (duration < .025f || duration > .36f) {
            firstUp = -1;
            return false;
        }
        firstUp = second ? -1 : t;
        return second;
    }
};

struct ModePinch {
    DoublePinch left, right;

    bool step(float t, Hands& hands, bool busy) {
        bool fromLeft = left.step(t, hands.pose[0], busy);
        bool fromRight = right.step(t, hands.pose[1], busy);
        if (!fromLeft && !fromRight)
            return false;
        *this = {};
        if (fromLeft == fromRight)
            return false;
        hands.dominant = fromLeft ? HandSide::Right : HandSide::Left;
        return true;
    }
};

struct Nameplate {
    V center;
    Facing axes;
    float scale;
    Nameplate(V p, V head) {
        scale = std::clamp((p - head).length(), .5f, 4.f);
        center = p - facing(p, head).up * (.061f * scale);
        axes = facing(center, head);
    }
    float miss(const Hand& hand) const {
        float alignment = hand.ray.dot(axes.normal);
        if (fabsf(alignment) < .05f)
            return 100;
        float along = (center - hand.origin).dot(axes.normal) / alignment;
        if (along < 0)
            return 100;
        V offset = hand.origin + hand.ray * along - center;
        return hypotf(std::max(0.f, fabsf(offset.dot(axes.right)) - .109f * scale), offset.dot(axes.up));
    }
};

struct Editor {
    std::vector<V> slots;
    int hover = -1, grab = -1;
    float depth = 0, reach = 0, entered = 0, aimed = 0;
    bool ready = false, moved = false;
    V preview, initial, offset;
    void open(V head, V forward, V right, V up, int count) {
        *this = {};
        for (int i = 0; i < count; i++) {
            int columns = std::min(3, count - (i / 3) * 3);
            float x = (i % 3 - (columns - 1) * .5f) * .265f;
            slots.push_back(head + forward * .88f + right * x + up * (.082f - .148f * (i / 3)));
        }
    }
    void cancel() {
        hover = grab = -1;
        ready = moved = false;
    }
    V point(int i, const std::vector<Light>& lights) const {
        return lights[i].placed ? lights[i].pos : slots[i];
    }
    int pick(const Hand& hand, V head, const std::vector<Light>& lights) const {
        int best = -1;
        float score = 2;
        for (int i = 0; i < (int)lights.size(); i++) {
            if (lights[i].hidden)
                continue;
            V p = point(i, lights), d = p - hand.origin;
            Nameplate plate(p, head);
            float along = d.dot(hand.ray);
            if (along < .04f)
                continue;
            float scale = plate.scale;
            V miss = hand.ray * along - d;
            float radius = std::max(.044f, scale * .06f);
            float nameMiss = plate.miss(hand);
            float dist = std::min(miss.length() / radius, nameMiss / (.039f * scale));
            if (dist > (hover == i ? 1.35f : 1.f))
                continue;
            float rank = dist + (hover == i ? -.2f : 0.f) + along * .025f;
            if (rank < score) {
                score = rank;
                best = i;
            }
        }
        return best;
    }
    int step(float t, const Hand& h, V head, const std::vector<Light>& lights, bool busy) {
        if (!h.valid || h.fist || busy) {
            cancel();
            return -1;
        }
        if (grab >= 0) {
            if (!h.pinch) {
                int drop = moved ? grab : -1;
                cancel();
                return drop;
            }
            // Ignore changes in aim as the fingers close.
            if (t - entered < .075f) {
                offset = initial - (h.origin + h.ray * depth);
                reach = (h.pos - head).length();
                return -1;
            }
            float delta = (h.pos - head).length() - reach;
            float amount = std::max(0.f, fabsf(delta) - .012f);
            float gain = std::min(12.f, 4.f + amount * 36);
            float range = std::clamp(depth + copysignf(amount * gain, delta), .18f, 6.f);
            V next = h.origin + h.ray * range + offset;
            if (!moved && (next - initial).length() < .028f)
                return -1;
            moved = true;
            preview = mix(preview, next, .3f);
            return -1;
        }
        if (!h.pinch) {
            ready = true;
            int next = pick(h, head, lights);
            if (next >= 0) {
                hover = next;
                aimed = t;
                depth = (point(next, lights) - h.origin).dot(h.ray);
            } else if (t - aimed > .11f)
                hover = -1;
        } else if (ready) {
            ready = false;
            if (hover >= 0 && t - aimed < .13f) {
                grab = hover;
                entered = t;
                initial = preview = point(grab, lights);
                offset = initial - (h.origin + h.ray * depth);
                reach = (h.pos - head).length();
            }
        }
        return -1;
    }
};

// The plus slot hides a light. Other slots restore lights at their saved positions.
struct Pocket {
    struct Slot {
        V pos;
        int lamp;
    };
    std::vector<Slot> slots;
    int hover = -1;
    bool ready = false;
    V center;
    int step(const Hand& primary, const Hand& secondary, V head, const std::vector<Light>& lights,
             bool dragging, float mirror = 1.f) {
        bool visible = !slots.empty();
        slots.clear();
        int previous = hover;
        hover = -1;
        if (!secondary.valid || !secondary.open || secondary.pinch ||
            std::max(secondary.facing(head), secondary.normal.y) < (visible ? .24f : .42f)) {
            ready = false;
            return -1;
        }
        auto axes = facing(secondary.pos, head);
        V next = secondary.pos - axes.right * (.11f * mirror) + axes.up * .052f + secondary.normal * .068f;
        if (!visible || (next - center).length() > .10f)
            center = next;
        else if (previous < 0)
            center = mix(center, next, .26f);
        auto add = [&](int lamp) {
            int n = slots.size();
            int col = (n + 1) % 3 - 1;
            slots.push_back({center + axes.right * (col * .078f * mirror) + axes.up * (n / 3 * .076f), lamp});
        };
        if (std::any_of(lights.begin(), lights.end(), [](auto& l) { return !l.hidden; }))
            add(-1);
        for (int i = 0; i < (int)lights.size(); i++)
            if (lights[i].hidden)
                add(i);
        if (!primary.valid || primary.fist) {
            ready = false;
            return -1;
        }
        float best = .043f;
        for (int i = 0; i < (int)slots.size(); i++) {
            if (dragging && slots[i].lamp >= 0)
                continue;
            float d = (primary.tip - slots[i].pos).length();
            if (previous == i)
                d -= .016f;
            if (d < best) {
                best = d;
                hover = i;
            }
        }
        bool pinch = ready && primary.pinch;
        ready = !primary.pinch;
        return !dragging && pinch && hover >= 0 ? slots[hover].lamp : -1;
    }
};
