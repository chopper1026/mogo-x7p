#ifndef EPD_POWER_POLICY_H
#define EPD_POWER_POLICY_H

#include <stdbool.h>
#include <stdint.h>
#include "standby.h"

typedef struct
{
    uint32_t started_at, timeout, revision;
    bool timing, failed;
    bool immediate; /* Skip the retry interval on the first eligible lock pass. */
} epd_power_policy_t;

/* All times are monotonic milliseconds. Zero timeout means never. A changed
 * owner revision starts a complete interval, including release of the last lock. */
bool epd_power_policy_update(epd_power_policy_t *policy, uint32_t now,
                             bool eligible, uint32_t revision, uint32_t timeout);
void epd_power_policy_activity(epd_power_policy_t *policy, uint32_t now);
void epd_power_policy_fail(epd_power_policy_t *policy, uint32_t timeout);
uint32_t epd_power_policy_delay(const epd_power_policy_t *policy, uint32_t now);

/* One lock cycle. Timed shutdown starts only after the board enters sleep. */
typedef struct
{
    standby_mode_t mode;
    uint32_t started_at;
    bool sleeping;
} epd_standby_t;

void epd_standby_cancel(epd_standby_t *cycle);
void epd_standby_sleep(epd_standby_t *cycle, uint32_t now);
uint32_t epd_standby_delay(const epd_standby_t *cycle, uint32_t now);
bool epd_standby_take_shutdown(epd_standby_t *cycle, uint32_t now);

#endif
