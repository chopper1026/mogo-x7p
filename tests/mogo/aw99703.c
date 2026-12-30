// SPDX-License-Identifier: GPL-3.0-only
/* Run the product board driver against an I2C register sink. Only RT-Thread
 * and the bus are substituted. A high-byte write latches the entire level. */
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "frontlight_device.h"

#define BSP_USING_RTTHREAD 1
#define INIT_COMPONENT_EXPORT(fn)
#define LOG_E(msg) do { assert(fail_at && writes==fail_at); ++faults; } while (0)
typedef int rt_err_t;
typedef int rt_off_t;
typedef size_t rt_size_t;
typedef struct rt_device *rt_device_t;
struct rt_device {
    int type;
    int (*init)(rt_device_t);
    size_t (*read)(rt_device_t,int,void *,size_t);
    size_t (*write)(rt_device_t,int,const void *,size_t);
    int (*control)(rt_device_t,int,void *);
};
struct rt_i2c_bus_device { struct rt_device parent; };
struct rt_i2c_msg { int addr,flags; uint8_t *buf; unsigned len; };
enum { RT_EOK, RT_EINVAL, RT_EIO, RT_ENOSYS, RT_I2C_WR, RT_Device_Class_Char,
       RT_DEVICE_FLAG_RDWR, RT_DEVICE_FLAG_STANDALONE, RT_DEVICE_OFLAG_RDWR,
       RT_DEVICE_FLAG_INT_TX, RT_DEVICE_FLAG_INT_RX, PIN_MODE_OUTPUT, PIN_LOW, PIN_HIGH };

static struct rt_i2c_bus_device bus;
static int enabled;
static uint8_t regs[8];
static unsigned latched, writes, fail_at, faults;
static void rt_pin_mode(int pin,int mode) { assert(pin==53 && mode==PIN_MODE_OUTPUT); }
static void rt_pin_write(int pin,int value) {
    assert(pin==53);
    enabled=value==PIN_HIGH;
    if (!enabled) { latched=0; memset(regs,0,sizeof regs); }
}
static struct rt_i2c_bus_device *rt_i2c_bus_device_find(const char *name) {
    assert(!strcmp(name,"i2c1"));
    return &bus;
}
static int rt_device_open(rt_device_t dev,int flags) {
    assert(dev==&bus.parent && flags);
    return RT_EOK;
}
static int rt_device_register(rt_device_t dev,const char *name,int flags) {
    assert(!strcmp(name,"lcdlight") && flags);
    return dev->init(dev);
}
static void rt_thread_mdelay(int ms) { assert(ms==1 && enabled); }
static int rt_i2c_transfer(struct rt_i2c_bus_device *dev,struct rt_i2c_msg *m,int count) {
    assert(dev==&bus && enabled && count==1 && m->addr==0x36 && m->len==2 && m->buf[0]<8);
    writes++;
    if (writes==fail_at) return 0;
    regs[m->buf[0]]=m->buf[1];
    if (m->buf[0]==7) latched=(regs[7]<<3)|(regs[6]&7);
    return 1;
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../../boards/sf32lb57-epd-gyd7n6/bsp_frontlight.c"
#pragma GCC diagnostic pop

uint16_t test_aw_read(void) {
    uint16_t q8=0;
    uint8_t percent=255;
    assert(frontlight.control(&frontlight,FRONTLIGHT_CTRL_GET_Q8,&q8)==RT_EOK);
    assert(frontlight.read(&frontlight,0,&percent,1)==1 && percent==frontlight_percent_from_q8(q8));
    return q8;
}
unsigned test_aw_sample(uint16_t q8,frontlight_mode_t mode) {
    assert(frontlight.control(&frontlight,FRONTLIGHT_CTRL_SET_MODE,&mode)==RT_EOK);
    unsigned before=writes, last=latched;
    assert(frontlight.control(&frontlight,FRONTLIGHT_CTRL_SET_Q8,&q8)==RT_EOK);
    assert(test_aw_read()==q8 && enabled==(q8!=0));
    if (enabled) assert((regs[AW99703_MODE]&AW99703_BACKLIGHT) && latched>0);
    if (last==latched) assert(writes==before);
    return latched;
}
void test_aw_init(void) {
    assert(frontlight_register()==RT_EOK);
    uint16_t bad=127;
    assert(frontlight.control(&frontlight,FRONTLIGHT_CTRL_SET_Q8,&bad)==-RT_EINVAL);
    bad=FRONTLIGHT_Q8_MAX+1;
    assert(frontlight.control(&frontlight,FRONTLIGHT_CTRL_SET_Q8,&bad)==-RT_EINVAL);
    assert(!enabled && !writes);
    /* Fail each startup transaction, including the final MODE write,
     * and both bytes of an update while lit. HWEN must return low. */
    uint16_t target=63*256+29;
    for (unsigned i=1;i<=8;i++) {
        if (i>6) test_aw_sample(33*256,FRONTLIGHT_MIXED);
        fail_at=writes+(i<=6?i:i-6);
        assert(frontlight.control(&frontlight,FRONTLIGHT_CTRL_SET_Q8,&target)==-RT_EIO);
        assert(!enabled && !latched && !test_aw_read() && faults==i);
        fail_at=0;
    }
    for (unsigned mode=0;mode<FRONTLIGHT_MODE_COUNT;mode++) {
        unsigned last=0;
        for (unsigned value=128;value<=FRONTLIGHT_Q8_MAX;value++) {
            unsigned next=test_aw_sample(value,(frontlight_mode_t)mode);
            assert(next>=last && next<=1024);
            if (!(value%256)) {
                unsigned level=frontlight_gamma_lut[value/256];
                assert(next==(mode==FRONTLIGHT_MIXED?(level*54+50)/100:level));
            }
            last=next;
        }
    }
    assert(test_aw_sample(0,FRONTLIGHT_MIXED)==0);
}
unsigned test_aw_output(uint8_t percent,frontlight_mode_t mode) {
    assert(frontlight.control(&frontlight,FRONTLIGHT_CTRL_SET_MODE,&mode)==RT_EOK);
    assert(frontlight.write(&frontlight,0,&percent,1)==1);
    assert(enabled==(percent!=0));
    if (enabled) assert((regs[AW99703_MODE]&AW99703_BACKLIGHT) && latched>0);
    return latched;
}
