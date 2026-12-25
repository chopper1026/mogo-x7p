#include "platform/epd_render_profile.h"
#include "mem_section.h"
#include <rtthread.h>
#include <rthw.h>
#include <rtm.h>
#include <string.h>
L2_RET_BSS_SECT_BEGIN(render_profile)
static struct {
    uint32_t calls, ticks, started, depth;
} render_profile[EPD_RENDER_DIAGNOSTIC_COUNT] L2_RET_BSS_SECT(render_profile);
static epd_render_diagnostic_t render_diagnostic_base L2_RET_BSS_SECT(render_profile);
L2_RET_BSS_SECT_END
volatile uint32_t epd_render_profile_generation;
static uint32_t render_profile_serial;
static bool render_legacy_window, render_diagnostic_window;

static int render_profile_init(void)
{
    memset(render_profile, 0, sizeof(render_profile));
    memset(&render_diagnostic_base, 0, sizeof(render_diagnostic_base));
    return RT_EOK;
}
INIT_COMPONENT_EXPORT(render_profile_init);

uint32_t epd_render_profile_begin_active(unsigned stage)
{
    rt_base_t level = rt_hw_interrupt_disable();
    uint32_t generation = epd_render_profile_generation;
    if (generation) {
        ++render_profile[stage].calls;
        if (!render_profile[stage].depth++)
            render_profile[stage].started = (uint32_t)rt_tick_get();
    }
    rt_hw_interrupt_enable(level);
    return generation;
}

void epd_render_profile_end_active(unsigned stage, uint32_t generation)
{
    rt_base_t level = rt_hw_interrupt_disable();
    if (generation == epd_render_profile_generation &&
        render_profile[stage].depth && !--render_profile[stage].depth)
        render_profile[stage].ticks += (uint32_t)rt_tick_get() - render_profile[stage].started;
    rt_hw_interrupt_enable(level);
}

static void render_profile_window_set(bool enabled)
{
    rt_base_t level = rt_hw_interrupt_disable();
    uint32_t now = (uint32_t)rt_tick_get();
    epd_render_profile_generation = 0;
    for (unsigned i = 0; i < EPD_RENDER_DIAGNOSTIC_COUNT; ++i) {
        if (render_profile[i].depth)
            render_profile[i].ticks += now - render_profile[i].started;
        render_profile[i].depth = 0;
    }
    if (enabled) {
        memset(render_profile, 0, sizeof(render_profile));
        if (!++render_profile_serial) ++render_profile_serial;
        epd_render_profile_generation = render_profile_serial;
    }
    rt_hw_interrupt_enable(level);
}

void epd_render_profile_window(bool enabled)
{
    rt_base_t level = rt_hw_interrupt_disable();
    render_legacy_window = enabled;
    if (!render_diagnostic_window) render_profile_window_set(enabled);
    rt_hw_interrupt_enable(level);
}
RTM_EXPORT(epd_render_profile_window);

void epd_render_profile_snapshot(epd_render_profile_t *out)
{
    if (!out) return;
    rt_base_t level = rt_hw_interrupt_disable();
    uint32_t now = (uint32_t)rt_tick_get();
    for (unsigned i = 0; i < EPD_RENDER_PROFILE_COUNT; ++i) {
        out->stage[i].calls = render_profile[i].calls;
        out->stage[i].ticks = render_profile[i].ticks + (render_profile[i].depth ?
            now - render_profile[i].started : 0);
    }
    rt_hw_interrupt_enable(level);
}
RTM_EXPORT(epd_render_profile_snapshot);

void epd_render_diagnostic_snapshot(epd_render_diagnostic_t *out)
{
    if (!out) return;
    rt_base_t level = rt_hw_interrupt_disable();
    uint32_t now = (uint32_t)rt_tick_get();
    for (unsigned i = 0; i < EPD_RENDER_DIAGNOSTIC_COUNT; ++i) {
        if (render_diagnostic_window) {
            out->stage[i].calls = render_profile[i].calls - render_diagnostic_base.stage[i].calls;
            out->stage[i].ticks = render_profile[i].ticks + (render_profile[i].depth ?
                now - render_profile[i].started : 0) - render_diagnostic_base.stage[i].ticks;
        } else out->stage[i] = render_diagnostic_base.stage[i];
    }
    rt_hw_interrupt_enable(level);
}

void epd_render_diagnostic_window(bool enabled)
{
    rt_base_t level = rt_hw_interrupt_disable();
    if (enabled) {
        if (!epd_render_profile_generation) render_profile_window_set(true);
        uint32_t now = (uint32_t)rt_tick_get();
        for (unsigned i = 0; i < EPD_RENDER_DIAGNOSTIC_COUNT; ++i) {
            render_diagnostic_base.stage[i].calls = render_profile[i].calls;
            render_diagnostic_base.stage[i].ticks = render_profile[i].ticks + (render_profile[i].depth ?
                now - render_profile[i].started : 0);
        }
        render_diagnostic_window = true;
    } else if (render_diagnostic_window) {
        epd_render_diagnostic_snapshot(&render_diagnostic_base);
        render_diagnostic_window = false;
        if (!render_legacy_window) render_profile_window_set(false);
    }
    rt_hw_interrupt_enable(level);
}
