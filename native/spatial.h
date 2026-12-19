#pragma once
#include "config.h"
#include <algorithm>
#include <cmath>
#include <vector>

struct V {
    float x = 0, y = 0, z = 0;
    V operator+(V b) const { return {x + b.x, y + b.y, z + b.z}; }
    V operator-(V b) const { return {x - b.x, y - b.y, z - b.z}; }
    V operator*(float s) const { return {x * s, y * s, z * s}; }
    float dot(V b) const { return x * b.x + y * b.y + z * b.z; }
    V cross(V b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
    float length() const { return sqrtf(dot(*this)); }
    V unit() const { return *this * (1 / std::max(.00001f, length())); }
};
inline V mix(V a, V b, float t) {
    return a + (b - a) * t;
}

struct Hand {
    bool valid = false, open = false, fist = false, pinch = false;
    V pos, normal, tip, ray, origin;
    float openness = 0;
    V knuckles;
    float curl = 0;
    bool lshape = false;  // thumb and index out, the other fingers folded
    float facing(V head) const { return normal.dot((head - pos).unit()); }
};

struct Hands {
    Hand pose[2]{};
    HandSide dominant = Config::dominantHand;

    int primaryIndex() const { return dominant == HandSide::Left ? 0 : 1; }
    const Hand& primary() const { return pose[primaryIndex()]; }
    const Hand& secondary() const { return pose[1 - primaryIndex()]; }
    float mirror() const { return dominant == HandSide::Left ? 1.f : -1.f; }
};

inline Hand recognize(const V* joints, V normal, bool pinched) {
    Hand h;
    h.valid = true;
    h.pos = joints[0];
    h.normal = normal;
    float width = std::clamp((joints[7] - joints[22]).length(), .055f, .095f);
    h.knuckles = ((joints[7] + joints[22]) * .5f - h.pos).unit();
    int folded = 0, straight = 0;
    for (int tip : {10, 15, 20, 25}) {
        V base = joints[tip - 3], middle = joints[tip - 2];
        if (base.length() > 0 && middle.length() > 0) {
            float bend = 1 - (middle - base).unit().dot((joints[tip] - middle).unit());
            h.curl += .25f * std::clamp((bend - .04f) / .64f, 0.f, 1.f);
        }
        float reach = (joints[tip] - h.pos).length() / width;
        h.openness += .25f * std::clamp((reach - .87f) / .64f, 0.f, 1.f);
        folded += reach < 1.02f;
        straight += reach > 1.38f;
    }
    // An extended index finger rules out a fist.
    h.fist = folded >= 3 && (joints[10] - h.pos).length() < width * 1.14f;
    h.open = straight >= 3;
    h.pinch = !h.fist && (joints[5] - joints[10]).length() < (pinched ? .039f : .023f);
    auto reach = [&](int tip) { return (joints[tip] - h.pos).length() / width; };
    h.lshape = !h.pinch && reach(10) > 1.38f && reach(15) < 1.25f && reach(20) < 1.25f && reach(25) < 1.25f &&
               (joints[5] - joints[7]).length() > width * .85f && (joints[5] - joints[10]).length() > width * 1.2f;
    h.tip = (joints[5] + joints[10]) * .5f;
    return h;
}

struct Light {
    V pos;
    int rgb = -1;
    bool placed = false, hidden = false, colorable = false;
    int level = 0;
};

constexpr int blackHole = -3;
constexpr auto& colors = Config::paletteColors;
constexpr int paletteSize = sizeof(colors) / sizeof(colors[0]);
constexpr float tau = 6.2831853f;
struct Action {
    static constexpr int Burst = -2, Shed = -3, Dim = -4, Paint = -5;
    int index = -1, value = 0;
    V origin{};
    float seed = 0;
    int lamp = -1;
};

constexpr V vertical{0, 1, 0};
struct Facing {
    V right, up, normal;
};
// Both eyes use the same upright label, even when the head tilts.
inline Facing facing(V point, V head) {
    V z = (head - point).unit();
    if (z.length() < .5f)
        z = {0, 0, 1};
    V x = vertical.cross(z);
    if (x.length() < .025f)
        x = V{0, 0, -1}.cross(z);
    x = x.unit();
    return {x, z.cross(x), z};
}

inline float smooth(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3 - 2 * x);
}
