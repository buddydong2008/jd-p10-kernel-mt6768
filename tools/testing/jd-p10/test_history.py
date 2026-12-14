"""Run actual P0 history recording and sysfs formatter with a counted fake bus."""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

src=(Path(sys.argv[1])/'drivers/power/supply/mediatek/charger/sgm4154x.c').read_text()
def excerpt(begin,end):
    return src[src.index(begin):src.index(end,src.index(begin))]
fields=excerpt('#define SGM_IIN','static bool sgm_supported')
record=excerpt('static void sgm_record','static int sgm_read(')
show=excerpt('static ssize_t p0_history_show','static DEVICE_ATTR(p0_history')
show+=excerpt('static void sgm_capture','static int sgm_enabled')
show+=excerpt('static ssize_t p0_irqs_show','static DEVICE_ATTR(p0_irqs')
pre=r'''
#include <stdio.h>
#include <stdbool.h>
#include <limits.h>
#include <assert.h>
#include <string.h>
#include <sys/types.h>
#define PAGE_SIZE 4096
#define BUILD_BUG_ON(c) _Static_assert(!(c),"bad buffer bound")
#define BIT(x) (1U<<(x))
#define min_t(t,x,y) ((t)(x)<(t)(y)?(t)(x):(t)(y))
#define scnprintf snprintf
#define dev_info_ratelimited(...) ((void)0)
#define dev_err_ratelimited(...) ((void)0)
typedef unsigned char u8;
typedef unsigned long long u64;
struct device {void *data;};
struct device_attribute {int unused;};
struct mutex {int held;};
#define dev_get_drvdata(d) ((d)->data)
#define mutex_lock(m) assert(++(m)->held==1)
#define mutex_unlock(m) assert(--(m)->held==0)
static u64 stamp;
static int reads, reply;
static u64 ktime_get_boottime_ns(void) {return ++stamp;}
static int i2c_smbus_read_byte_data(void *client,u8 reg) {
    (void)client; (void)reg; reads++; return reply;
}
'''
test=r'''
int main(void) {
    struct sgm4154x s={0};
    struct device d={&s};
    char a[PAGE_SIZE],b[PAGE_SIZE];
    assert(p0_history_show(&d,NULL,a)==4 && !strcmp(a,"0 0\n"));
    reply=0x3c;
    assert(sgm_read_locked(&s,8)==0x3c);
    sgm_read_locked(&s,8);
    sgm_read_locked(&s,9);
    assert(s.recorded==1 && reads==3);
    s.irq_count=1;
    reply=128; sgm_read_locked(&s,14); sgm_read_locked(&s,10);
    reply=0x3c; sgm_read_locked(&s,8);
    reply=0xdc; sgm_read_locked(&s,8);
    reply=-121; sgm_read_locked(&s,0);
    p0_history_show(&d,NULL,a);
    assert(!strcmp(a,"6 6\n1 0 08 60\n2 1 0e 128\n3 1 0a 128\n"
                     "4 1 08 60\n5 1 08 220\n6 1 00 -121\n"));
    assert(reads==8);
    for(int i=0;i<100;i++) {
        s.irq_count++;
        reply=i; sgm_read_locked(&s,14);
    }
    int n=p0_history_show(&d,NULL,a);
    assert(n>0 && n<PAGE_SIZE && n==p0_history_show(&d,NULL,b));
    assert(!strcmp(a,b) && !strncmp(a,"106 64\n43 38 0e 36\n",19));
    assert(strstr(a,"106 101 0e 99\n") && !s.io_lock.held && reads==108);
    stamp=ULLONG_MAX-64; s.irq_count=UINT_MAX; reply=INT_MIN;
    for(int i=0;i<64;i++) sgm_read_locked(&s,14);
    assert(p0_history_show(&d,NULL,a)==64*47+7 && reads==172);
    struct sgm4154x chip={0};
    d.data=&chip; reply=0;
    sgm_capture(&chip,false);
    assert(chip.handled==0 && reads==175);
    for(int i=1;i<=61;i++) {
        reply=i;
        sgm_capture(&chip,true);
    }
    reply=-121;
    sgm_capture(&chip,true);
    sgm_capture(&chip,false);
    n=p0_irqs_show(&d,NULL,a);
    assert(n>0 && n<PAGE_SIZE && n==p0_irqs_show(&d,NULL,b));
    assert(!strcmp(a,b) && !strncmp(a,"62 48\n",6));
    assert(strstr(a," 15 15 15 15\n") && !strstr(a," 14 14 14 14\n"));
    assert(strstr(a," 62 -121 -121 -121\n") && chip.latch_errors==1);
    assert(reads==175+62*3 && !chip.io_lock.held);
    puts("PASS 48 IRQ rows and 3 reads per IRQ");
    puts("PASS no extra reads, IRQ correlation, repeats, errno, FIFO wrap and size bound");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=str(Path(tmp)/'test-history')
    subprocess.run(shlex.split(os.environ.get('HOSTCC','cc'))+
                   ['-std=c11','-Wall','-Werror','-x','c','-','-o',exe],
                   input='\n'.join((pre,fields,record,show,test)),text=True,check=True)
    subprocess.run([exe],check=True)
