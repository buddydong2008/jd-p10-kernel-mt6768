"""Exercise the P0 state function and PMIC lookup, using no kernel or hardware."""
from pathlib import Path
import os, sys, shlex, subprocess, tempfile

k = Path(sys.argv[1])
src = (k/'drivers/power/supply/mediatek/charger/mtk_charger.c').read_text()
pmic = (k/'drivers/misc/mediatek/pmic/mt6358/v1/pmic_dummy_chr_type_det.c').read_text()
def fn(txt, sig):
    i = txt.index(sig)
    return txt[i:txt.index('\n}',i)+2]

pre = r'''
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <string.h>
enum { CHARGER_UNKNOWN, STANDARD_HOST, CHARGING_HOST, NONSTANDARD_CHARGER, STANDARD_CHARGER };
struct charger_manager { bool jd_session,charger_thread_polling; int chr_type; };
struct charger_device {int ops_lock,dev;};
static struct charger_device device;
static int in,out,refs,rc,missing;
static void mtk_charger_plug_in(struct charger_manager *m,int t) {
 assert(!m->jd_session); m->chr_type=t; in++;
}
static void mtk_charger_plug_out(struct charger_manager *m) {
 assert(m->jd_session); out++;
}
static struct charger_device *get_charger_by_name(const char *name) {
 assert(!strcmp(name,"primary_chg")); if (missing) return NULL; refs++; return &device;
}
static void mutex_lock(int *p){assert(!*p); *p=1;}
static void mutex_unlock(int *p){assert(*p); *p=0;}
static int charger_dev_get_ext_chgtyp(struct charger_device *d){assert(d->ops_lock);return rc;}
static void put_device(int *p){assert(p==&device.dev && !device.ops_lock);refs--;}
'''
post = r'''
int main(void){
 struct charger_manager m={0};
 missing=1;
 assert(jd_p10_source_type()==-ENODEV && refs==0);
 missing=0;
 for(rc=-128;rc<=255;rc++) {
  bool valid=rc==STANDARD_HOST||rc==CHARGING_HOST||rc==STANDARD_CHARGER;
  assert(jd_p10_source_type()==rc && !refs && !device.ops_lock);
  assert(jd_p10_manage(&m,1,rc)==valid);
  assert(m.charger_thread_polling && !out);
  assert(m.chr_type==(valid?rc:CHARGER_UNKNOWN));
 }
 assert(in==1);
 assert(!jd_p10_manage(&m,-EIO,STANDARD_HOST));
 assert(!jd_p10_manage(&m,-EAGAIN,STANDARD_CHARGER));
 assert(!jd_p10_manage(&m,1,-EREMOTEIO));
 assert(!jd_p10_manage(&m,1,CHARGER_UNKNOWN));
 assert(jd_p10_manage(&m,1,STANDARD_HOST));
 assert(!out && in==1);
 assert(!jd_p10_manage(&m,0,STANDARD_HOST));
 assert(!jd_p10_manage(&m,0,CHARGER_UNKNOWN));
 assert(out==1 && !m.charger_thread_polling && !m.jd_session);
 assert(!jd_p10_manage(&m,1,CHARGER_UNKNOWN));
 assert(!jd_p10_manage(&m,0,CHARGER_UNKNOWN));
 assert(out==1 && in==1);
 assert(jd_p10_manage(&m,1,CHARGING_HOST) && in==2);
}
'''
with tempfile.TemporaryDirectory() as t:
    code = '\n'.join([pre,fn(pmic,'int jd_p10_source_type('),fn(src,'static bool jd_p10_manage('),post])
    exe=t+'/session'
    subprocess.run(shlex.split(os.environ.get('CC','cc')) + ['-std=c11','-Wall','-Werror','-x','c','-','-o',exe],input=code.encode(),check=True)
    subprocess.run([exe],check=True)
print('PASS PMIC errors/refcounts, 384 classifications, unknown and I/O, detach and recovery')
