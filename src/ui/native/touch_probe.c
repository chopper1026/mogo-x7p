// SPDX-License-Identifier: GPL-3.0-only
/* Engineering-only link wrappers keep the paired board and SDK intact. */
#ifdef MOGO_TOUCH_TRACE
#include <rtthread.h>
#include <rtdevice.h>
#include "drv_touch.h"
#include "touch_trace.h"

void __real_rt_touch_drivers_register(touch_drv_t drv);
rt_err_t __real_rt_touch_irq_pin_attach(rt_uint32_t mode,void (*handler)(void *),void *arg);

static rt_err_t (*read_contact)(touch_msg_t);
static void (*on_irq)(void *);

static rt_err_t traced_read(touch_msg_t msg) {
    rt_err_t result=read_contact(msg);
    if (msg) touch_trace_report(msg->event==TOUCH_EVENT_DOWN,msg->x,msg->y,
                               result==RT_EOK || result==RT_EEMPTY?NULL:"read_error");
    return result;
}

void __wrap_rt_touch_drivers_register(touch_drv_t drv) {
    /* The paired X7pro has a single FT5446U driver. */
    if (!read_contact && drv && drv->ops && drv->ops->read_point) {
        read_contact=drv->ops->read_point;
        drv->ops->read_point=traced_read;
    }
    __real_rt_touch_drivers_register(drv);
}

static void traced_irq(void *arg) {
    touch_trace_irq();
    on_irq(arg);
}

rt_err_t __wrap_rt_touch_irq_pin_attach(rt_uint32_t mode,void (*handler)(void *),void *arg) {
    on_irq=handler;
    return __real_rt_touch_irq_pin_attach(mode,traced_irq,arg);
}
#endif
