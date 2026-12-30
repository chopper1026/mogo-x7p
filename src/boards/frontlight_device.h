/* SPDX-License-Identifier: Apache-2.0 */
#ifndef EPD_FRONTLIGHT_DEVICE_H
#define EPD_FRONTLIGHT_DEVICE_H
#include <stdint.h>

typedef enum {
    FRONTLIGHT_MIXED = 0,
    FRONTLIGHT_COOL,
    FRONTLIGHT_WARM,
    FRONTLIGHT_MODE_COUNT
} frontlight_mode_t;

/* lcdlight control arguments point to frontlight_mode_t. */
#define FRONTLIGHT_CTRL_GET_MODE 0x1001
#define FRONTLIGHT_CTRL_SET_MODE 0x1002

/* The SDK still reads/writes whole percentages. Only the ramp owner uses
 * these uint16_t controls, in units of 1/256 of a percent. */
#define FRONTLIGHT_CTRL_GET_Q8 0x1003
#define FRONTLIGHT_CTRL_SET_Q8 0x1004
#define FRONTLIGHT_Q8_ONE 256u
#define FRONTLIGHT_Q8_MAX (100u * FRONTLIGHT_Q8_ONE)

static inline uint8_t frontlight_percent_from_q8(uint16_t q8)
{
    return (uint8_t)((q8 + FRONTLIGHT_Q8_ONE / 2u) / FRONTLIGHT_Q8_ONE);
}

void bsp_frontlight_power_off(void);

#endif
