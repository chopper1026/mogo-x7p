// SPDX-License-Identifier: GPL-3.0-only
#include "touch_trace.h"
#ifdef MOGO_TOUCH_TRACE
#include <rtthread.h>
#include <rthw.h>
#include "ui/ui_nav_layout.h"

/* Single HCPU. No printing or allocation from the IRQ or touch worker.
 * Preserve both ends of a contact even when the SDK coalesces moves. */
typedef struct {
    uint32_t id,ms,value;
    const char *name;
    int16_t a,b;
} trace_event_t;
enum { CAPACITY=128 };
static trace_event_t records[CAPACITY];
static unsigned written,read_at,missing;
static volatile unsigned irqs;
static volatile uint32_t irq_at;
static unsigned serial,points;
static uint32_t started;
#ifdef MOGO_READER_TOUCH_TRACE
unsigned reader_touch;
#endif

void touch_trace_event(unsigned id,const char *name,int a,int b,unsigned value) {
    rt_base_t level=rt_hw_interrupt_disable();
    if (written-read_at==CAPACITY) ++missing;
    else {
        records[written%CAPACITY]=(trace_event_t){id,rt_tick_get(),value,name,a,b};
        ++written;
    }
    rt_hw_interrupt_enable(level);
}

void touch_trace_irq(void) {
    irq_at=rt_tick_get();
    ++irqs;
}

void touch_trace_report(int pressed,unsigned x,unsigned y,const char *fault) {
    /* Redact touches away from the navigation strip and its near misses. */
    int px=y>=UI_NAV_TOUCH_TOP-48?(int)x:-1;
    int py=px<0?-1:(int)y;
    if (pressed) {
        if (!points++) {
            ++serial;
            started=rt_tick_get();
            touch_trace_event(serial,"down",px,py,irqs);
            touch_trace_event(serial,"irq",0,0,irq_at);
        }
        return;
    }
    if (fault) touch_trace_event(points?serial:0,fault,0,0,irqs);
    if (points) {
        touch_trace_event(serial,"up",px,py,points);
        points=0;
    } else if (!fault) touch_trace_event(0,"empty",0,0,irqs);
}

/* The SDK calls rx_indicate synchronously on the read_point worker. */
unsigned touch_trace_receive(int lift,int first) {
    unsigned id=serial;
    if (first || lift) touch_trace_event(id,lift?"rx_up":"rx_down",0,0,rt_tick_get()-started);
    return id;
}

void touch_trace_flush(void) {
    /* Bound work per UI pass, even if input arrives during serial output. */
    for (unsigned i=0;i<CAPACITY;i++) {
        rt_base_t level=rt_hw_interrupt_disable();
        if (read_at==written) {
            rt_hw_interrupt_enable(level);
            break;
        }
        trace_event_t e=records[read_at%CAPACITY];
        unsigned seq=++read_at;
        rt_hw_interrupt_enable(level);
        rt_kprintf("TP %u %u %u %s %d %d %u\n",seq,e.id,e.ms,e.name,(int)e.a,(int)e.b,e.value);
    }
    rt_base_t level=rt_hw_interrupt_disable();
    unsigned n=missing;
    missing=0;
    rt_hw_interrupt_enable(level);
    if (n) rt_kprintf("TP LOST %u\n",n);
}
#endif
