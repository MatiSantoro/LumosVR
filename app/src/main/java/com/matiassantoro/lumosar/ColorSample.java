package com.matiassantoro.lumosar;

import java.nio.ByteBuffer;

/** Small loupe sampled directly from YUV_420_888, including interleaved chroma planes. */
final class ColorSample {
    static final int SIDE = 65;

    record Plane(ByteBuffer data, int row, int pixel) {
        int at(int x, int y) {
            return data.get(data.position() + y * row + x * pixel) & 255;
        }
    }

    private static int clip(int n) { return Math.max(0, Math.min(255, n)); }

    // Full-range BT.601, as the headset camera reports luma from 0 to 255.
    static int rgb(int y, int u, int v) {
        int l = 256 * y + 128;
        int r = clip((l + 359 * (v - 128)) >> 8);
        int g = clip((l - 88 * (u - 128) - 183 * (v - 128)) >> 8);
        int b = clip((l + 454 * (u - 128)) >> 8);
        // RGB zero is an off command in Lumos.
        return Math.max(1, r << 16 | g << 8 | b);
    }

    // Average of a 3x3 grid, spaced by `gap` pixels, around (x, z).
    private static int average(Plane y, Plane u, Plane v, int x, int z, int gap) {
        int l = 0, a = 0, b = 0;
        for (int dx = -gap; dx <= gap; dx += gap) {
            for (int dy = -gap; dy <= gap; dy += gap) {
                l += y.at(x + dx, z + dy);
                a += u.at((x + dx) / 2, (z + dy) / 2);
                b += v.at((x + dx) / 2, (z + dy) / 2);
            }
        }
        return rgb((l+4)/9, (a+4)/9, (b+4)/9);
    }

    static int[] loupe(Plane y, Plane u, Plane v, int width, int height) {
        int[] result = new int[SIDE * SIDE];
        int stride = Math.max(1, Math.min(width, height) / 300);
        for (int i = 0; i < result.length; ++i)
            result[i] = average(y, u, v, width / 2 + (i % SIDE - SIDE / 2) * stride,
                height / 2 + (i / SIDE - SIDE / 2) * stride, 1);
        // The picked color covers the small ring in the middle, so sensor noise averages out.
        result[result.length / 2] = average(y, u, v, width / 2, height / 2, 2 * stride);
        return result;
    }
}
