// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>

typedef int rt_err_t, rt_base_t;
typedef uint8_t rt_uint8_t;
typedef uint16_t rt_uint16_t;
typedef uint32_t rt_uint32_t;
typedef void *rt_thread_t;
struct rt_i2c_bus_device { int id; };
struct rt_mutex { int locked; };
struct sem { unsigned value; };
struct touch_drivers { struct sem *isr_sem; };
typedef struct msg { unsigned event, x, y; } *touch_msg_t;
enum { RT_EOK, RT_EEMPTY, RT_ERROR, RT_EBUSY, RT_EIO };
enum { PIN_LOW, PIN_HIGH, TOUCH_EVENT_DOWN, TOUCH_EVENT_UP, PIN_IRQ_MODE_FALLING, PIN_IRQ_MODE_LOW_LEVEL };
#define TOUCH_IRQ_PIN 1
#define RT_ASSERT assert
#define LOG_E(...) ((void)0)
static bool irq, fail_bus, fail_enable, edge_on_enable;
static unsigned pin = PIN_HIGH, wakes;
static uint8_t sample[5], mode;
static rt_base_t rt_hw_interrupt_disable(void) { return 0; }
static void rt_hw_interrupt_enable(rt_base_t level) { assert(!level); }
static int rt_pin_read(int id) { assert(id == TOUCH_IRQ_PIN); return pin; }
static int rt_sem_release(struct sem *sem) { ++sem->value; return RT_EOK; }
static void rt_mutex_release(struct rt_mutex *lock) { assert(lock->locked); lock->locked = 0; }
static rt_err_t touch_lock_take(void);
static rt_err_t touch_resume_locked(void) { assert(false); return RT_ERROR; }
static int rt_touch_irq_pin_enable(unsigned enabled);
static int rt_touch_irq_pin_detach(void) { return RT_EOK; }
static int rt_touch_irq_pin_attach(unsigned m, void (*handler)(void *), void *arg)
{ assert(m && handler && !arg); return RT_EOK; }
static rt_err_t read_regs(uint8_t reg, uint8_t n, uint8_t *data);
static rt_err_t write_reg(uint8_t reg, uint8_t value);
#include "ft.inc"

static rt_err_t touch_lock_take(void)
{
    assert(!touch_lock.locked);
    touch_lock.locked = 1;
    return RT_EOK;
}
static int rt_touch_irq_pin_enable(unsigned enabled)
{
    if (enabled && fail_enable) return RT_ERROR;
    irq = enabled;
    if (enabled && edge_on_enable) { edge_on_enable = false; irq_handler(NULL); }
    return RT_EOK;
}
static rt_err_t read_regs(uint8_t reg, uint8_t n, uint8_t *data)
{
    if (fail_bus) return RT_ERROR;
    if (reg == FT_ID_G_MODE) { assert(n == 1); *data = mode; }
    else { assert(reg == FT_TD_STATUS && n == sizeof(sample)); memcpy(data, sample, n); }
    return RT_EOK;
}
static rt_err_t write_reg(uint8_t reg, uint8_t value)
{
    assert(reg == FT_ID_G_MODE);
    mode = value;
    return RT_EOK;
}
static void wake(void) { ++wakes; }

int main(void)
{
    struct rt_i2c_bus_device bus = {0};
    struct sem sem = {0};
    struct msg msg;
    driver.isr_sem = &sem;
    ft_bus = &bus;
    touch_state = TOUCH_ACTIVE;
    touch_standby_wake_cb = wake;
    assert(!touch_system_suspended && !touch_supply_suspended && !touch_lock_ready);
    assert(touch_enable_irq_locked() == RT_EOK);
    irq_handler(NULL);
    assert(sem.value == 1 && !irq && bsp_touch_ft5446_active());
    --sem.value;
    assert(bsp_touch_ft5446_set_poll_standby(true, false) == -RT_EBUSY);
    sample[0] = 1; sample[1] = 1; sample[2] = 5; sample[3] = 2; sample[4] = 6;
    assert(read_point(&msg) == RT_EOK && msg.event == TOUCH_EVENT_DOWN && msg.x == 261 && msg.y == 518);
    for (unsigned i = 0; i < 50; ++i) {
        irq_handler(NULL);
        sample[1] = 0x81; sample[2]++;
        assert(read_point(&msg) == RT_EOK && msg.x == 262+i && !irq && !sem.value);
    }
    assert(bsp_touch_ft5446_active() && bsp_touch_ft5446_set_poll_standby(true, false) == -RT_EBUSY);
    sample[0] = 0;
    assert(read_point(&msg) == RT_EEMPTY && msg.event == TOUCH_EVENT_UP && msg.x == 311 && msg.y == 518);
    assert(irq && !touch_contact_active && !sem.value);
    /* Second down during the masked interval, then a stuck-low interrupt. */
    sample[0] = 1;
    assert(read_point(&msg) == RT_EOK && !irq);
    pin = PIN_LOW;
    sample[0] = 0;
    assert(read_point(&msg) == RT_EOK && msg.event == TOUCH_EVENT_UP);
    sample[0] = 2;
    assert(read_point(&msg) == RT_EOK && msg.event == TOUCH_EVENT_DOWN && !irq);
    sample[0] = 0x10;
    assert(read_point(&msg) == RT_EOK && msg.event == TOUCH_EVENT_UP);
    assert(read_point(&msg) == RT_EEMPTY && irq && !sem.value);
    /* An ISR during re-arm has already queued the next sample. */
    sample[0] = 1;
    assert(read_point(&msg) == RT_EOK);
    sample[1] = 0x40; edge_on_enable = true;
    assert(read_point(&msg) == RT_EEMPTY && sem.value == 1 && !irq);
    --sem.value;
    pin = PIN_HIGH;
    fail_bus = true;
    assert(read_point(&msg) == RT_ERROR && irq && !touch_contact_active && msg.event == TOUCH_EVENT_UP);
    fail_bus = false;
    assert(bsp_touch_ft5446_set_poll_standby(true, false) == RT_EOK && touch_poll_standby);
    irq_handler(NULL);
    assert(wakes == 1 && !irq && !sem.value);
    edge_on_enable = true;
    assert(bsp_touch_ft5446_set_poll_standby(false, false) == RT_EOK && sem.value == 1);
    assert(touch_contact_active && !irq);
    --sem.value;
    sample[1] = 0;
    assert(read_point(&msg) == RT_EOK && !irq);
    sample[3] = 0xf0;
    assert(read_point(&msg) == RT_EEMPTY && irq);
    /* A synthetic wake may also win the race against the IRQ. */
    touch_queue_contact();
    irq_handler(NULL);
    assert(sem.value == 1 && !irq);
    --sem.value;
    fail_enable = true;
    assert(read_point(&msg) == RT_ERROR && touch_state == TOUCH_FAULT && !irq && !bsp_touch_ft5446_active());
    puts("PASS FT5446 sampling, fast retap, stuck INT, failed read/rearm and standby wake");
}
