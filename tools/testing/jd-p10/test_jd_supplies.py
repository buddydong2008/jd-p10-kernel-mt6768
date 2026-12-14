"""Execute the P0 supply code with a counted class/devres test double."""
from pathlib import Path
import os, shlex, subprocess, sys, tempfile

src = (Path(sys.argv[1])/'drivers/power/supply/mediatek/charger/mtk_chg_type_det.c').read_text()
block = src[src.index('#define JD_NO_SAMPLE'):src.index('#endif\n\nstatic int mt_charger_probe')]
probe = src[src.index('static int mt_charger_probe'):src.index('static int mt_charger_remove')]
assert probe.index('return jd_register_supplies') < probe.index('if (!port)') < probe.index('power_supply_register(')
assert 'put_device(&port->dev)' in probe
pre = r'''
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <stdbool.h>
#include <sys/types.h>
#define PAGE_SIZE 4096
#define scnprintf snprintf
#define ARRAY_SIZE(x) (sizeof(x)/sizeof(*(x)))
#define DEFINE_MUTEX(x) int x
#define mutex_lock(x) assert(++*(x)==1)
#define mutex_unlock(x) assert(--*(x)==0)
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,y) ((x)=(y))
#define IS_ERR(x) ((long)(x)<0)
#define PTR_ERR(x) ((long)(x))
#define DEVICE_ATTR(a,b,c,d) int dev_attr_ ## a
typedef unsigned long long u64;
enum { CHARGER_UNKNOWN=0, STANDARD_HOST=1, CHARGING_HOST=2, STANDARD_CHARGER=4 };
enum power_supply_usb_type { POWER_SUPPLY_USB_TYPE_UNKNOWN, POWER_SUPPLY_USB_TYPE_SDP,
 POWER_SUPPLY_USB_TYPE_CDP, POWER_SUPPLY_USB_TYPE_DCP };
enum power_supply_type { POWER_SUPPLY_TYPE_UNKNOWN, POWER_SUPPLY_TYPE_MAINS, POWER_SUPPLY_TYPE_USB };
enum power_supply_property { POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_ONLINE, POWER_SUPPLY_PROP_USB_TYPE };
struct device {int dummy;};
struct device_attribute {int dummy;};
struct platform_device {struct device dev; void *data;};
struct charger_device {struct device dev;};
struct power_supply_config {void *drv_data;};
union power_supply_propval {int intval;};
struct power_supply {struct power_supply_desc *desc; void *data;};
struct power_supply_desc {
 enum power_supply_usb_type *usb_types;
 unsigned num_usb_types, num_properties;
 enum power_supply_type type;
 enum power_supply_property *properties;
 const char *name;
 int (*get_property)(struct power_supply *, enum power_supply_property, union power_supply_propval *);
 void *set_property;
};
struct mt_charger {
 struct power_supply_desc chg_desc,usb_desc,ac_desc,main_desc;
 struct power_supply *chg_psy,*usb_psy,*ac_psy,*main_psy;
};
static struct charger_device primary;
static struct power_supply list[4];
static int refs,available,changes,fail,n,kicks;
static struct charger_device *get_charger_by_name(const char *s) {
 assert(!strcmp(s,"primary_chg")); refs+=available; return available?&primary:NULL;
}
static void put_device(struct device *d) {assert(d==&primary.dev);refs--;}
static void power_supply_changed(struct power_supply *s) {assert(s); changes++;}
static void *power_supply_get_drvdata(struct power_supply *s) {return s->data;}
static struct power_supply *devm_power_supply_register(struct device *d,
 struct power_supply_desc *desc,struct power_supply_config *cfg) {
 assert(!desc->set_property && desc->get_property && n<4);
 if (n==fail) return (void *)-EIO;
 list[n]=(struct power_supply){desc,cfg->drv_data};return &list[n++];
}
static int device_create_file(struct device *d,int *a) {return fail==4?-EIO:0;}
static void device_remove_file(struct device *d,int *a) {}
static void platform_set_drvdata(struct platform_device *p, void *d) {p->data=d;}
static void jd_p10_charger_kick(void) {kicks++;}
'''
test = r'''
static int get(struct power_supply *s,int prop) {
 union power_supply_propval v;
 int ret=s->desc->get_property(s,prop,&v);
 return ret?ret:v.intval;
}
int main(void) {
 struct platform_device p={0}; struct mt_charger m={0};
 char buf[4096];
 jd_p10_publish(1,1,true,true);
 for(fail=0;fail<5;fail++) {
  n=0;
  assert(jd_register_supplies(&p,&m)==-EIO && n==fail);
  assert(!jd_owner && !kicks && !p.data);
 }
 n=0;
 assert(!jd_register_supplies(&p,&m) && n==4 && kicks==1 && jd_owner==&m);
 assert(get(m.usb_psy,POWER_SUPPLY_PROP_ONLINE)==1);
 for(available=0;available<=1;available++)
  assert(get(m.main_psy,POWER_SUPPLY_PROP_PRESENT)==available && refs==0);
 int tests[][6]={{-5,1,-ENODATA,-ENODATA,-ENODATA,0},{0,4,0,0,0,0},
  {1,0,1,-ENODATA,-ENODATA,0},{1,-5,1,-ENODATA,-ENODATA,0},
  {1,192,1,-ENODATA,-ENODATA,0},{1,4,1,0,1,3},{1,2,1,1,0,2},{1,1,1,1,0,1}};
 for(unsigned i=0;i<ARRAY_SIZE(tests);i++) {
  int *t=tests[i]; int old=changes;
  for(int j=0;j<100;j++) jd_p10_publish(t[0],t[1],true,true);
  assert(changes==old+3);
  assert(get(m.chg_psy,POWER_SUPPLY_PROP_ONLINE)==t[2]);
  assert(get(m.usb_psy,POWER_SUPPLY_PROP_ONLINE)==t[3]);
  assert(get(m.ac_psy,POWER_SUPPLY_PROP_ONLINE)==t[4]);
  assert(get(m.usb_psy,POWER_SUPPLY_PROP_USB_TYPE)==t[5]);
 }
 assert(p0_session_show(NULL,NULL,buf)>0 && strstr(buf,"passes=801 cable=1 source=1 polling=1 session=1"));
 jd_unregister_supplies(&p);
 jd_p10_publish(0,0,false,false);
 assert(!jd_owner && changes==24);
 puts("PASS 5 registration failures, early publish, 8 states, dedup, primary refs, teardown");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    binary = tmp+'/supply'
    subprocess.run(shlex.split(os.environ.get('HOSTCC','cc')) +
                   ['-std=c11','-Wall','-Werror','-x','c','-','-o',binary],
                   input=pre+block+test, text=True, check=True)
    subprocess.run([binary],check=True)
