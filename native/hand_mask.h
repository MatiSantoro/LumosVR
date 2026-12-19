#pragma once
#include "spatial.h"

// Build the depth mask from the current hand pose only.
struct HandMask {
    std::vector<V> vertices;
    void tri(V a, V b, V c) { vertices.insert(vertices.end(), {a, b, c}); }
    void strip(V a, V b, V c, V d) {
        tri(a, b, c);
        tri(b, c, d);
    }
    void bone(V a, V b, float ra, float rb) {
        V axis = (b - a).unit();
        if (axis.length() < .5f)
            return;
        V x = axis.cross(fabsf(axis.x) < .8f ? V{1, 0, 0} : V{0, 1, 0}).unit();
        V y = axis.cross(x);
        V prev = x;
        for (int i = 1; i <= 8; i++) {
            float angle = tau * i / 8.f;
            V next = x * cosf(angle) + y * sinf(angle);
            strip(a + prev * ra, b + prev * rb, a + next * ra, b + next * rb);
            tri(a + prev * ra, a + next * ra, a - axis * ra);
            tri(b + prev * rb, b + next * rb, b + axis * rb);
            prev = next;
        }
    }
    void add(const V* p, const float* radius, V normal) {
        for (int base : {2, 6, 11, 16, 21}) {
            int end = base + (base == 2 ? 3 : 4);
            for (int j = base; j < end; j++) {
                if (!radius[j] || !radius[j + 1])
                    continue;
                bone(p[j], p[j + 1], radius[j], radius[j + 1]);
            }
        }
        if (!radius[1] || !radius[7] || !radius[22])
            return;
        V side = (p[22] - p[7]) * .37f;
        V border[] = {p[1] - side, p[7], p[12], p[17], p[22], p[1] + side};
        if (!radius[12])
            border[2] = mix(p[7], p[22], .333f);
        if (!radius[17])
            border[3] = mix(p[7], p[22], .667f);
        V n = normal * std::clamp(side.length() * .58f, .012f, .02f);
        for (int i = 0; i < 6; i++) {
            V a = border[i], b = border[(i + 1) % 6];
            tri(p[0] + n, a + n, b + n);
            tri(p[0] - n, a - n, b - n);
            strip(a + n, b + n, a - n, b - n);
        }
    }
};
