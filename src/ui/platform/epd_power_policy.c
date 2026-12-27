#include "epd_power_policy.h"

bool epd_power_policy_update(epd_power_policy_t *policy, uint32_t now,
                             bool eligible, uint32_t revision, uint32_t timeout)
{
    /* Background events must not restart a failed peripheral transition. */
    if (policy->failed && policy->timeout == timeout) return false;
    policy->failed = false;
    if (!eligible || !timeout)
    {
        policy->timing = false;
        return false;
    }
    if (policy->immediate)
    {
        policy->immediate = false;
        return true;
    }
    if (!policy->timing || policy->revision != revision || policy->timeout != timeout)
    {
        policy->timing = true;
        policy->started_at = now;
        policy->timeout = timeout;
        policy->revision = revision;
    }
    return (uint32_t)(now - policy->started_at) >= timeout;
}

void epd_power_policy_activity(epd_power_policy_t *policy, uint32_t now)
{
    if (policy->failed) policy->timing = false;
    policy->failed = false;
    policy->started_at = now;
}

void epd_power_policy_fail(epd_power_policy_t *policy, uint32_t timeout)
{
    policy->timing = false;
    policy->timeout = timeout;
    policy->failed = true;
}

uint32_t epd_power_policy_delay(const epd_power_policy_t *policy, uint32_t now)
{
    if (!policy->timing) return UINT32_MAX;
    uint32_t elapsed = now - policy->started_at;
    return elapsed >= policy->timeout ? 0 : policy->timeout - elapsed;
}

void epd_standby_cancel(epd_standby_t *cycle)
{
    *cycle = (epd_standby_t){.mode = STANDBY_SLEEP};
}

void epd_standby_sleep(epd_standby_t *cycle, uint32_t now)
{
    cycle->started_at = now;
    cycle->sleeping = true;
}

uint32_t epd_standby_delay(const epd_standby_t *cycle, uint32_t now)
{
    if (cycle->mode == STANDBY_OFF) return 0;
    uint32_t duration = standby_minutes(cycle->mode) * 60000u;
    if (!cycle->sleeping || !duration) return UINT32_MAX;
    uint32_t elapsed = now - cycle->started_at;
    return elapsed >= duration ? 0 : duration - elapsed;
}

bool epd_standby_take_shutdown(epd_standby_t *cycle, uint32_t now)
{
    if (epd_standby_delay(cycle, now)) return false;
    /* A rejected or cancelled power request must not loop on this lock. */
    epd_standby_cancel(cycle);
    return true;
}
