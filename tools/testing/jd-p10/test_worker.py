#!/usr/bin/env python3
"""Run the patched C worker on the host with stubbed hardware and workqueue."""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path.cwd()
src = (root / 'drivers/misc/mediatek/extcon/extcon-mtk-usb.c').read_text()
start = src.index("static void jd_p10_detect(")
worker = src[start:src.index("\n}", start) + 2]
prelude = r'''
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <limits.h>
struct work_struct {int unused;};
struct delayed_work {struct work_struct work;};
struct mtk_extcon_info {
    int jd_sample;
    unsigned int c_role;
    struct delayed_work jd_work;
    void *role_sw, *edev, *dev;
};
enum usb_role {USB_ROLE_NONE, USB_ROLE_HOST, USB_ROLE_DEVICE};
enum {DUAL_PROP_DR_HOST, DUAL_PROP_DR_DEVICE, DUAL_PROP_DR_NONE};
enum {EXTCON_USB=1, PMIC_RGS_CHRDET_ADDR=0xa88, PMIC_RGS_CHRDET_MASK=1,
      PMIC_RGS_CHRDET_SHIFT=5, system_freezable_wq=1};
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define to_delayed_work(p) container_of(p,struct delayed_work,work)
#define msecs_to_jiffies(n) (n)
#define dev_info(...) ((void)0)
#define dev_warn_ratelimited(...) ((void)0)
static int sample, fail_switch, fail_notify, calls, notifications, delay;
static enum usb_role actual;
static int pmic_read_interface(int reg,unsigned *v,int mask,int shift) {
    assert(reg==0xa88 && mask==1 && shift==5);
    if(sample < 0) return sample;
    *v=sample;
    return 0;
}
static int usb_role_switch_set_role(void *sw,enum usb_role role) {
    assert(sw && role!=USB_ROLE_HOST);
    calls++;
    if(fail_switch) return -5;
    actual=role;
    return 0;
}
static int extcon_set_state_sync(void *dev,int type,int present) {
    assert(dev && type==EXTCON_USB && present==(actual==USB_ROLE_DEVICE));
    notifications++;
    return fail_notify ? -5 : 0;
}
static void queue_delayed_work(int q,struct delayed_work *w,int d) {
    assert(q==system_freezable_wq && w && !delay);
    delay=d;
}
'''
tests = r'''
static struct mtk_extcon_info e;
static void init(void) {
    e=(struct mtk_extcon_info){.jd_sample=-1,.c_role=UINT_MAX,.role_sw=&e,.edev=&e};
    calls=notifications=0;
    actual=USB_ROLE_NONE;
}
static int tick(int s) {
    delay=0; sample=s;
    jd_p10_detect(&e.jd_work.work);
    assert(delay==40 || delay==250);
    return delay;
}
int main(void) {
    init();
    assert(tick(1)==40 && calls==0);
    assert(tick(1)==250 && calls==1 && actual==USB_ROLE_DEVICE);
    for(int i=0;i<500;i++) tick(1);
    assert(calls==1 && notifications==1);
    tick(0); tick(1); tick(1);
    assert(calls==1);
    tick(-5); tick(0); tick(-5); tick(0);
    assert(calls==1 && actual==USB_ROLE_DEVICE);
    tick(0); assert(calls==2 && actual==USB_ROLE_NONE);
    tick(1); tick(1); assert(calls==3 && actual==USB_ROLE_DEVICE);
    init(); tick(0); tick(0); assert(calls==1 && actual==USB_ROLE_NONE);
    tick(1); fail_switch=1; tick(1);
    assert(actual==USB_ROLE_NONE && notifications==1);
    fail_switch=0; tick(1); assert(actual==USB_ROLE_DEVICE && notifications==2);
    fail_notify=1; tick(0); tick(0); assert(actual==USB_ROLE_NONE);
    fail_notify=0; tick(1); tick(1);
    assert(actual==USB_ROLE_DEVICE && e.c_role==DUAL_PROP_DR_DEVICE);
    init(); tick(-19); tick(-5); tick(1); assert(!calls);
    tick(1); assert(actual==USB_ROLE_DEVICE);
    puts("PASS cold-plug, steady, bounce, read error, detach/replug, no cable, switch retry, notify recovery, late PMIC");
}
'''
with tempfile.TemporaryDirectory() as directory:
    exe = str(Path(directory) / 'test-worker')
    subprocess.run(shlex.split(os.environ.get('HOSTCC', 'cc')) +
                   ['-std=c11', '-Wall', '-Wextra', '-Werror', '-x', 'c', '-', '-o', exe],
                   input=prelude + worker + tests, text=True, check=True)
    subprocess.run([exe], check=True)
