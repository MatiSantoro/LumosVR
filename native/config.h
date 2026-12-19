#pragma once

enum class HandSide { Left, Right };
enum class FusionMix { Srgb, LinearRgb, Oklab };

namespace Config {
constexpr HandSide dominantHand = HandSide::Right; // Used until the first double pinch.
constexpr float stretchDistance = .48f;            // Distance in meters for a burst.
constexpr float pullHoldSeconds = .70f;           // Closed fist aimed at one lit lamp.
constexpr float aimRayGrowth = .055f;             // Extra aim radius per meter of light distance.
constexpr float aimRayMinRadius = .14f;           // Minimum projected aim radius, in meters.
constexpr float aimRayMaxRadius = .38f;           // Maximum projected aim radius, in meters.
constexpr float paletteScale = 1.f;                // Size and spacing of the color orbs.
constexpr float aimTolerance = 1.f;                // Higher values allow less precise palm alignment.
constexpr float fusionDistance = .22f;              // Orb center distance to show fusion preview.
constexpr float fusionPreviewSeconds = .08f;        // Stable near time before preview can be confirmed.
constexpr float fusionAnimationSeconds = 1.2f;      // Visible merge animation after confirmation.
constexpr FusionMix fusionMix = FusionMix::Oklab;    // Compare Srgb, LinearRgb and Oklab.
constexpr bool soundEnabled = true;

// Keep nine nonzero RGB colors. Zero means off.
constexpr int paletteColors[] = {0xff2420, 0xff630c, 0xffba3d, 0x52ff56, 0x13ffe0,
                                 0x2194ff, 0x9533ff, 0xff329c, 0xffefcf};
static_assert(stretchDistance > .075f && pullHoldSeconds > 0 && aimRayGrowth > 0 &&
              aimRayMinRadius > 0 && aimRayMaxRadius >= aimRayMinRadius &&
              paletteScale > 0 && aimTolerance > 0);
static_assert(sizeof(paletteColors) / sizeof(int) == 9);
static_assert([] {
    for (int rgb : paletteColors)
        if (rgb <= 0 || rgb > 0xffffff)
            return false;
    return true;
}());
} // namespace Config
