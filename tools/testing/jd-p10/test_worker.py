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
chg = (root / 'drivers/power/supply/mediatek/charger/mtk_chg_type_det.c').read_text()
def extract(text, signature):
    i = text.index(signature)
    return text[i:text.index("\n}", i)+2]
cache = extract(src, "static bool jd_cable_present;")
sample_helpers = src[src.index("static int jd_sampled_cable"):src.index("static void jd_p10_detect")].split("#endif")[0]
query = extract(chg, "bool upmu_is_chr_det(void)")
sink = extract(src, "static int jd_p1_data_port(")
prelude = r'''
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <string.h>
#define WRITE_ONCE(x,v) ((x)=(v))
#define READ_ONCE(x) (x)
#include <stddef.h>
#include <stdio.h>
#include <limits.h>
struct work_struct {int unused;};
struct delayed_work {struct work_struct work;};
struct mtk_extcon_info {
    int jd_sample;
    unsigned int c_role;
    struct delayed_work jd_work;
    void *tcpc_dev, *role_sw, *edev, *dev;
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
#ifdef CONFIG_JD_P10_USB_CHRDET
static void jd_p10_charger_kick(void) {}
#endif
static int sample, fail_switch, fail_notify, calls, notifications, delay;
static enum usb_role actual;
#ifdef CONFIG_JD_P10_USB_CHRDET
static int pmic_read_interface(int reg,unsigned *v,int mask,int shift) {
    assert(reg==0xa88 && mask==1 && shift==5);
    if(sample < 0) return sample;
    *v=sample;
    return 0;
}
#else
enum {TYPEC_ATTACHED_SNK=1,POWER_SUPPLY_PROP_PRESENT,POWER_SUPPLY_PROP_USB_TYPE,
      POWER_SUPPLY_USB_TYPE_UNKNOWN,POWER_SUPPLY_USB_TYPE_SDP,
      POWER_SUPPLY_USB_TYPE_CDP,POWER_SUPPLY_USB_TYPE_DCP};
union power_supply_propval {int intval;};
struct power_supply {int ref;};
static struct power_supply supply;
static int vbus, typ, missing;
static int tcpm_inquire_typec_attach_state(void *dev) {(void)dev; return sample;}
static struct power_supply *power_supply_get_by_name(const char *name) {
    assert(!strcmp(name,"sgm4154x-charger"));
    if (missing) return NULL;
    supply.ref++;
    return &supply;
}
static void power_supply_put(struct power_supply *p) {assert(p->ref==1); p->ref--;}
static int power_supply_get_property(struct power_supply *p,int prop,union power_supply_propval *v) {
    assert(p->ref==1);
    v->intval=prop==POWER_SUPPLY_PROP_PRESENT?vbus:typ;
    return v->intval<0?v->intval:0;
}
#endif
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
    assert(!upmu_is_chr_det());
    init();
#ifdef CONFIG_TCPC_HUSB311
    sample=1; vbus=1; typ=POWER_SUPPLY_USB_TYPE_UNKNOWN;
    tick(1); tick(1); assert(!calls && upmu_is_chr_det());
    typ=POWER_SUPPLY_USB_TYPE_SDP;
    tick(1); tick(1); assert(actual==USB_ROLE_DEVICE && calls==1);
    vbus=-5; tick(1); assert(upmu_is_chr_det() && calls==1);
    missing=1; tick(1); missing=0; assert(calls==1);
    vbus=0; tick(1); tick(1); assert(!upmu_is_chr_det() && actual==USB_ROLE_NONE);
    vbus=1; typ=POWER_SUPPLY_USB_TYPE_DCP;
    tick(1); tick(1); assert(upmu_is_chr_det() && actual==USB_ROLE_NONE);
    typ=-5; tick(1); assert(actual==USB_ROLE_NONE);
    typ=POWER_SUPPLY_USB_TYPE_CDP;
    tick(1); tick(1); assert(actual==USB_ROLE_DEVICE);
    tick(0); tick(0); assert(!upmu_is_chr_det() && actual==USB_ROLE_NONE);
    assert(!supply.ref);
    puts("PASS sink VBUS independent of SDP/CDP/DCP/unknown, refs and faults");
#else
    assert(tick(1)==40 && calls==0 && !upmu_is_chr_det());
    assert(tick(1)==250 && calls==1 && actual==USB_ROLE_DEVICE);
    assert(upmu_is_chr_det());
    for(int i=0;i<500;i++) tick(1);
    assert(calls==1 && notifications==1);
    tick(0); tick(1); tick(1);
    assert(calls==1);
    tick(-5); tick(0); tick(-5); tick(0);
    assert(calls==1 && actual==USB_ROLE_DEVICE);
    tick(0); assert(!upmu_is_chr_det()); assert(calls==2 && actual==USB_ROLE_NONE);
    tick(1); tick(1); assert(calls==3 && actual==USB_ROLE_DEVICE);
    init(); tick(0); tick(0); assert(calls==1 && actual==USB_ROLE_NONE);
    tick(1); fail_switch=1; tick(1);
    assert(actual==USB_ROLE_NONE && notifications==1 && upmu_is_chr_det());
    fail_switch=0; tick(1); assert(actual==USB_ROLE_DEVICE && notifications==2);
    fail_notify=1; tick(0); tick(0); assert(actual==USB_ROLE_NONE);
    fail_notify=0; tick(1); tick(1);
    assert(actual==USB_ROLE_DEVICE && e.c_role==DUAL_PROP_DR_DEVICE);
    init(); tick(-19); tick(-5); tick(1); assert(!calls);
    tick(1); assert(actual==USB_ROLE_DEVICE);
    puts("PASS cold-plug, steady, bounce, read error, detach/replug, no cable, switch retry, notify recovery, late PMIC");
#endif
}
'''
with tempfile.TemporaryDirectory() as directory:
    exe = str(Path(directory) / 'test-worker')
    for config in ("JD_P10_USB_CHRDET", "TCPC_HUSB311"):
        flags = ["-DCONFIG_" + config, "-DCONFIG_EXTCON_MTK_USB", "-DCONFIG_CHARGER_SGM415XX"]
        units = [prelude, cache, query, sink if config=="TCPC_HUSB311" else sample_helpers, worker, tests]
        subprocess.run(shlex.split(os.environ.get('HOSTCC', 'cc')) + flags +
                       ['-std=c11', '-Wall', '-Wextra', '-Werror', '-x', 'c', '-', '-o', exe],
                       input="\n".join(units), text=True, check=True)
        subprocess.run([exe], check=True)
