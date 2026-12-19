#pragma once
#include "spatial.h"

// The critically damped spring assumes a fixed target during this frame.
inline V followLight(V pos, V& velocity, V target, float dt, float rate, float limit = 0) {
    V delta = pos - target;
    if (dt > .1f || (limit > 0 && delta.length() > .25f)) {
        velocity = {};
        return target;
    }
    V slope = velocity + delta * rate;
    float decay = expf(-rate * dt);
    velocity = (velocity - slope * (rate * dt)) * decay;
    V offset = (delta + slope * dt) * decay;
    if (!limit)
        return target + offset;
    return target + offset * (limit / std::max(limit, offset.length()));
}

struct Palette {
    V position[paletteSize]{}, velocity[paletteSize]{};
    float scale[paletteSize]{}, glow[paletteSize]{}, focus[paletteSize]{};
    int hover = -1;
    float last = -1, opened = -1;
    bool visible = false, locked = false, nearby = false;
    V center, previousHand;
    float swirl = 0, spin = 0;
    V palm, returning[paletteSize]{};
    float closed = -1, brightness[paletteSize]{};

    void close(float t) {
        visible = nearby = false;
        hover = -1;
        closed = t;
        for (int i = 0; i < paletteSize; ++i) {
            returning[i] = position[i];
            brightness[i] = glow[i];
            focus[i] = 0;
        }
    }

    float stir(V hand, V normal, float dt) {
        if (dt <= 0 || dt > .1f || (hand - previousHand).length() > .15f) {
            center = previousHand = hand;
            spin = 0;
            return 0;
        }
        // Estimate rotation speed around the moving center of the hand path.
        V radius = previousHand - center;
        float area = radius.cross(hand - previousHand).dot(normal);
        float speed = area / (dt * (radius.dot(radius) + .0025f));
        float drive = std::clamp(speed * .81f, -6.f, 6.f);
        if (fabsf(drive) < .24f)
            drive = 0;
        spin += (drive - spin) * (1 - expf(-dt * (drive == 0 ? 5.f : 11.f)));
        float delta = spin * dt;
        swirl += delta;
        center = mix(center, hand, 1 - expf(-dt * 4));
        previousHand = hand;
        return delta;
    }

    // Use the same orb positions for drawing and selection.
    int step(float t, const Hand& primary, const Hand& secondary, V head, bool allowed, float mirror = 1.f) {
        float dt = last < 0 ? 0 : std::max(0.f, t - last);
        last = t;
        if (primary.valid && primary.open && !primary.pinch)
            locked = false;
        bool secondaryHolding = visible && (secondary.pinch || secondary.fist);
        bool show = allowed && !locked && secondary.valid &&
                    ((secondary.open && !secondary.pinch) || secondaryHolding) &&
                    std::max(secondary.facing(head), secondary.normal.y) > (visible ? .24f : .42f);
        if (secondary.valid)
            palm = secondary.pos + secondary.normal * .025f;
        if (visible && !show)
            close(t);
        bool opening = show && !visible;
        if (opening)
            opened = t;
        visible = show;
        int previous = hover;
        hover = -1;
        float nearest = .048f * Config::paletteScale;
        constexpr V scatter[] = {{-.166f, .154f, -.017f}, {-.076f, .177f, .023f},  {.023f, .137f, -.014f},
                                 {-.209f, .062f, .018f},  {-.111f, .092f, -.022f}, {-.018f, .087f, .024f},
                                 {-.160f, .012f, -.012f}, {-.053f, .009f, .023f},  {.041f, .029f, -.011f}};
        auto axes = facing(secondary.pos, head);
        if (opening && (closed < 0 || t - closed > .31f))
            swirl = 0;
        float deltaAngle = show ? stir(secondary.pos, axes.normal, opening ? 0 : dt) : 0;
        V pivot{};
        if (deltaAngle != 0) {
            for (V p : position)
                pivot = pivot + p;
            pivot = pivot * (1.f / paletteSize);
        }
        V source = secondary.pos + secondary.normal * .068f;
        for (int i = 0; i < paletteSize; i++) {
            float phase = i * 2.39f;
            float age = t - opened - .021f * ((i * 5 + 2) % paletteSize);
            float wake = smooth(age / .29f);
            if (show) {
                scale[i] = glow[i] = std::max(wake, glow[i] * expf(-dt * 5));
                V spot = scatter[i] + V{.005f * sinf(t * 1.6f + phase), .007f * sinf(t * 2.1f + phase),
                                        .005f * cosf(t * 1.4f + phase)};
                // Mirror the layout while keeping rotation in the direction of hand motion.
                float turn = swirl * mirror;
                float angle = turn + .14f * (sinf(phase + turn) - sinf(phase));
                float x = spot.x + .064f, y = spot.y - .085f;
                spot.x = x * cosf(angle) - y * sinf(angle) - .064f;
                spot.y = x * sinf(angle) + y * cosf(angle) + .085f;
                spot.x *= mirror;
                spot = spot * Config::paletteScale;
                V world = source + axes.right * spot.x + axes.up * spot.y + axes.normal * spot.z;
                V p = mix(secondary.pos + secondary.normal * .025f, world, .44f + .56f * glow[i]);
                bool close = previous == i && primary.valid &&
                             (primary.tip - position[i]).length() < .064f * Config::paletteScale;
                if (opening) {
                    velocity[i] = {};
                    if (glow[i] < .01f)
                        position[i] = palm;
                } else if (close && (p - position[i]).length() < .16f) {
                    velocity[i] = {};
                } else {
                    float free = smooth((age - .26f) / .18f);
                    if (deltaAngle != 0) {
                        V r = position[i] - pivot;
                        float step = deltaAngle * free * (1 + .14f * cosf(phase + turn));
                        V tangent = axes.normal.cross(r);
                        position[i] = position[i] + tangent * sinf(step) +
                                      axes.normal.cross(tangent) * (1 - cosf(step));
                    }
                    float rate = 23 + free * (7.5f + 2.4f * sinf(phase + .3f) - 23);
                    V delta = p - position[i];
                    float slack = free * (.027f + .012f * cosf(phase));
                    p = p - delta * (slack / (.006f + slack + delta.length()));
                    position[i] = followLight(position[i], velocity[i], p, dt, rate);
                }
            } else if (closed >= 0) {
                float ageClosed = t - closed;
                float k = smooth(std::min(ageClosed, .19f) / .31f);
                position[i] = mix(returning[i], palm, k);
                scale[i] = brightness[i] * (1 - k);
                glow[i] = brightness[i] * (1 - smooth((ageClosed - .025f) / .165f));
            }
        }
        // Keep nearby orbs apart during fast hand movements.
        if (show) {
            for (int i = 0; i < paletteSize; ++i) {
                if (glow[i] < .6f)
                    continue;
                for (int j = 0; j < i; ++j) {
                    if (glow[j] < .6f)
                        continue;
                    V delta = position[i] - position[j];
                    float distance = delta.length();
                    constexpr float spacing = .042f * Config::paletteScale;
                    if (distance >= spacing)
                        continue;
                    V push = delta.unit() * (spacing - distance);
                    float share = previous == i ? 0.f : previous == j ? 1.f : .5f;
                    position[i] = position[i] + push * share;
                    position[j] = position[j] - push * (1 - share);
                }
            }
        }
        float guard = (nearby ? .165f : .125f) * Config::paletteScale;
        nearby = false;
        const Hand* selector = &primary;
        if (secondaryHolding && secondary.valid && (secondary.pinch || secondary.fist))
            selector = &secondary;
        if (show && selector->valid) {
            for (int i = 0; i < paletteSize; ++i) {
                float d = std::min((selector->tip - position[i]).length(), (selector->pos - position[i]).length());
                nearby |= d < guard;
                if (glow[i] <= .48f)
                    continue;
                if (previous == i)
                    d -= .012f * Config::paletteScale;
                if (d < nearest) {
                    nearest = d;
                    hover = i;
                }
            }
        }
        for (int i = 0; i < paletteSize; i++)
            focus[i] += ((hover == i ? 1.f : 0.f) - focus[i]) * (1 - expf(-dt * 23));
        if (show && selector->valid && (selector->pinch || selector->fist) && (hover >= 0 || previous >= 0)) {
            int chosen = previous >= 0 ? previous : hover;
            nearby = false;
            locked = true;
            glow[chosen] = 0;
            close(t);
            return chosen;
        }
        return -1;
    }
};

struct Gathering {
    int color = 0;
    float glow = 0, speed = 0, last = -1;
    float core = 0;

    // Start the animation when the light arrives, regardless of the response time.
    void land(float age) {
        float x = 15 * age;
        core = 1 - expf(-x) * (cosf(x) + sinf(x));
        if (age >= .5f)
            *this = {};
    }

    void step(float t, float goal) {
        float dt = last < 0 ? 0 : t - last;
        last = t;
        constexpr float damping = 16, frequency = 24;
        float offset = glow - goal;
        float slope = (speed + damping * offset) / frequency;
        float decay = expf(-damping * dt);
        float c = cosf(frequency * dt), s = sinf(frequency * dt);
        float next = decay * (offset * c + slope * s);
        glow = goal + next;
        speed = frequency * decay * (slope * c - offset * s) - damping * next;
        if (goal == 0 && glow <= .001f)
            *this = {};
    }
};

struct PalmLight {
    Gathering gathering;
    bool caught = false;
    float last = -1, openness = 0;
    V pos, velocity;
    float visibility() const { return smooth((openness - .23f) / .62f); }
    void step(float t, const Hand& hand, V head) {
        float dt = last < 0 ? 0 : std::max(t - last, 0.f);
        last = t;
        float desired = hand.fist ? 0 : hand.open && !hand.pinch ? 1 : hand.openness;
        float folded = smooth((hand.curl - .24f) / .62f);
        desired *= 1 - folded * (1 - smooth((hand.openness - .42f) / .56f));
        openness += (desired - openness) * (1 - expf(-dt * (desired > openness ? 10.f : 14.f)));
        V drift{.004f * sinf(1.9f * t), .007f * sinf(2.4f * t), .004f * cosf(1.65f * t)};
        V above = hand.pos + hand.normal * .073f + vertical * .034f + drift;
        if (caught) {
            // While the palm still faces the lamp, keep the catch visible
            // above the hand until the palm turns upward.
            V towardEye = (head - hand.pos).unit();
            float away = smooth(-hand.normal.dot(towardEye) / .65f);
            V visible = hand.pos + towardEye * .065f + vertical * .069f + drift;
            above = mix(above, visible, away);
        }
        V closed = hand.pos + hand.knuckles * .023f;
        V target = mix(closed, above, smooth(openness));
        if (dt == 0) {
            velocity = {};
            pos = target;
        } else {
            float open = smooth(openness);
            pos = followLight(pos, velocity, target, dt, 49 - 22 * open, .012f + .031f * open);
        }
    }
};

struct Afterglow {
    V position, velocity;
    int color = 0;
    float start = -1, last = -1;
    float step(float t, const Hand& hand) {
        float age = std::clamp((t - start) / .6f, 0.f, 1.f);
        float dt = t - last;
        last = t;
        if (hand.valid) {
            V delta = hand.pos + hand.normal * .073f + vertical * .034f - position;
            V reach = delta.unit() * std::min(.15f, delta.length());
            velocity = mix(velocity, reach * (6 * (1 - age)), 1 - expf(-dt * 12));
        } else
            velocity = velocity * expf(-dt * 8);
        position = position + velocity * dt;
        return 1 - smooth(age);
    }
};

struct PalmBend {
    V normal, position, normalSpeed, speed;
    float last = -1;

    void step(float t, V end, V direction) {
        float dt = t - last;
        if (last < 0 || dt > .10f || (end - position).length() > .40f) {
            position = end;
            normal = direction;
            speed = normalSpeed = {};
        } else {
            position = followLight(position, speed, end, dt, 22);
            normal = followLight(normal, normalSpeed, direction, dt, 12);
        }
        last = t;
    }
};

// The last segment meets the palm at a right angle.
struct ArcPath {
    V a, b, join, first, second, catchUp, palmOffset, bow;
    float split = 1, tail = 0;

    ArcPath(V start, V end, V bendA, V bendB, V palmNormal, const PalmBend* bend = nullptr)
        : a(start), b(end), join(end), first(bendA), second(bendB) {
        if (palmNormal.dot(palmNormal) < .5f)
            return;
        V normal = bend && bend->normal.length() > .001f ? bend->normal.unit() : palmNormal.unit();
        if (bend) {
            b = bend->position;
            catchUp = end - b;
        }
        float length = std::max(.01f, (b - a).length());
        tail = std::min(.14f, length * .16f);
        join = b + normal * tail;
        float handle = std::min(.36f, (.5f * length - tail) / 3);
        // Wrist rotation changes only the end of the arc.
        bow = bendB;
        second = (b - a) * (1.f / 3);
        palmOffset = normal * (tail + handle);
        // Keep the speed constant where the curve meets the straight segment.
        split = 3 * handle / (3 * handle + tail);
    }

    float spread(float u) const { return split == 1 ? 1 : smooth((split - u) / .32f); }

    V point(float u, V braid = {}) const {
        // Apply the full position offset before the straight segment to keep its angle.
        V correction = catchUp * smooth((u - .48f) / (split - .48f));
        if (u >= split && split < 1)
            return mix(join, b, (u - split) / (1 - split)) + correction;
        float q = u / split;
        float w = q * (1 - q);
        V body = mix(a, b, q) + mix(first, second, q) * (3 * w);
        if (split < 1) {
            body = body + bow * (64 * w * w * w);
            V steer = (join - b) * (q * q * q) + palmOffset * (3 * q * w);
            body = body + steer * smooth((q - .25f) / .70f);
        }
        return correction + body + braid * (4 * u * (1 - u) * spread(u));
    }

    // Use distance along the arc to keep the tip moving at a steady speed.
    float reveal(float fraction) const {
        if (fraction <= 0 || fraction >= 1)
            return fraction;
        constexpr int count = 24;
        float distance[count + 1]{};
        V prev = a;
        for (int i = 1; i <= count; ++i) {
            V next = point(float(i) / count);
            distance[i] = distance[i - 1] + (next - prev).length();
            prev = next;
        }
        float goal = distance[count] * fraction;
        for (int i = 1; i <= count; ++i) {
            if (distance[i] >= goal)
                return (i - 1 + (goal - distance[i - 1]) / std::max(.00001f, distance[i] - distance[i - 1])) /
                       count;
        }
        return 1;
    }
};

struct AimArc {
    int target = -1, color = 0, fromColor = 0;
    bool giving = false;
    V end, from;
    float seed = 0, changed = -1, last = -1, appeared = -1;
    float growth(float t) const {
        float k = std::clamp((t - appeared) / .5f, 0.f, 1.f);
        return k + .5f * k * (1 - k);
    }
    void step(float t, int index, V point, int rgb, bool outbound) {
        if (target < 0 || t - last > .10f || giving != outbound) {
            appeared = t;
            seed = fmodf(t * 37.173f, 90.f);
            from = point;
            fromColor = rgb;
            changed = t;
        } else if (target != index) {
            from = end;
            fromColor = color;
            changed = t;
        }
        giving = outbound;
        target = index;
        last = t;
        float k = smooth((t - changed) / .135f);
        end = mix(from, point, k);
        color = 0;
        for (int shift : {0, 8, 16}) {
            int a = (fromColor >> shift) & 255, b = (rgb >> shift) & 255;
            color |= int(a + (b - a) * k + .5f) << shift;
        }
    }
};

struct ParticleFlow {
    float phase = 0, last = -1;
    float advance(float t, float strength) {
        float dt = last < 0 ? 0 : std::clamp(t - last, 0.f, .05f);
        last = t;
        phase += dt * (.45f + 2.25f * strength);
        return phase;
    }
};

struct Flight {
    static constexpr float pullDuration = .55f;
    float time = -1;
    V start;
    int color = 0, index = -1;
    bool giving = false;
    float tension = 0, failedAt = -1;
    bool waiting() const { return index >= 0 && !giving && tension > 0; }
    float progress(float t) const { return waiting() ? -1.f : (t - time) / (giving ? .52f : pullDuration); }
    bool receiving(float t) const { return index >= 0 && !giving && progress(t) < 1; }
    void signal(float t, int ms) {
        if (ms > 0)
            tension = 1;
        else if (ms == 0) {
            time = t;
            tension = 0;
        } else
            failedAt = t;
    }
};
