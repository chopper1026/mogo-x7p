// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
static inline uint8_t ui_image_dither_gray(uint8_t gray, int x, int y) {
    static const uint8_t bayer4[4][4] = {
        { 0,  8,  2, 10},
        {12,  4, 14,  6},
        { 3, 11,  1,  9},
        {15,  7, 13,  5},
    };
    const unsigned base = gray / 17u;
    if (base >= 15u) return 0xff;
    const unsigned remainder = gray - base * 17u;
    const unsigned threshold = bayer4[(unsigned)y & 3u][(unsigned)x & 3u];
    const unsigned bump = remainder * 16u > threshold * 17u ? 1u : 0u;
    return (uint8_t)((base + bump) * 17u);
}
/// 封面采样后压深中间调，保留黑白端点；最终灰阶或黑白量化由调用方完成。
/// Deepen cover midtones after sampling without shifting black or white endpoints; callers quantize to gray or BW.
static inline uint8_t ui_image_cover_tone(uint8_t gray, uint8_t contrast) {
    int value = 128 + ((int)gray - 128) * contrast / 100;
    if (value <= 0) return 0;
    if (value >= 255) return 255;
    return (uint8_t)(value - (5 * value * (255 - value) + 2048) / 4096);
}

static inline uint8_t ui_image_wallpaper_base_tone(uint8_t gray) {
    uint32_t g = gray;
    return (uint8_t)(g - (g * g * (255u - g) + 49152u) / 98304u);
}
/// 只对偏亮灰阶增加压深，向纯白平滑收回。/ Deepen lighter grays only, easing back to unchanged white.
static inline uint8_t ui_image_wallpaper_highlight_delta(uint8_t gray) {
    if (gray <= 160u) return 0;
    uint32_t hi = gray - 160u;
    return (uint8_t)((hi * hi * (255u - gray) + 8192u) / 16384u);
}
/// 在16级量化前拉开浅灰层次，纯黑与纯白不变。
/// Separate near-white wallpaper tones before 16-level quantization, keeping black and white fixed.
static inline uint8_t ui_image_wallpaper_tone(uint8_t gray) {
    return ui_image_wallpaper_base_tone(gray) - ui_image_wallpaper_highlight_delta(gray);
}
