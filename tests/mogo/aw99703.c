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
#define LOG_E(msg) assert(0)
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
static unsigned latched;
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
    regs[m->buf[0]]=m->buf[1];
    if (m->buf[0]==7) latched=(regs[7]<<3)|(regs[6]&7);
    return 1;
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../../boards/sf32lb57-epd-gyd7n6/bsp_frontlight.c"
#pragma GCC diagnostic pop

void test_aw_init(void) { assert(frontlight_register()==RT_EOK); }
unsigned test_aw_output(uint8_t percent,frontlight_mode_t mode) {
    assert(frontlight.control(&frontlight,FRONTLIGHT_CTRL_SET_MODE,&mode)==RT_EOK);
    assert(frontlight.write(&frontlight,0,&percent,1)==1);
    assert(enabled==(percent!=0));
    if (enabled) assert((regs[AW99703_MODE]&AW99703_BACKLIGHT) && latched>0);
    return latched;
}
