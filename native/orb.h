#pragma once
#include "spatial.h"

// Use a subdivided octahedron for orbs, halos and sparks.
template <int subdivisions = 2>
inline const std::vector<V>& sphereMesh() {
    static const std::vector<V> vertices = [] {
        std::vector<V> mesh;
        auto refine = [&](auto&& self, V a, V b, V c, int depth) -> void {
            if (!depth) {
                mesh.insert(mesh.end(), {a, b, c});
                return;
            }
            V ab = (a + b).unit(), bc = (b + c).unit(), ca = (c + a).unit();
            self(self, a, ab, ca, depth - 1);
            self(self, b, bc, ab, depth - 1);
            self(self, c, ca, bc, depth - 1);
            self(self, ab, bc, ca, depth - 1);
        };
        for (float x : {-1.f, 1.f})
            for (float y : {-1.f, 1.f})
                for (float z : {-1.f, 1.f})
                    refine(refine, {x, 0, 0}, {0, y, 0}, {0, 0, z}, subdivisions);
        return mesh;
    }();
    return vertices;
}
