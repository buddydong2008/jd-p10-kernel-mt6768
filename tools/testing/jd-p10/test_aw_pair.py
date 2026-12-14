"""Host regression for the exact JD P10 pair callbacks, with a fake bus and crypto."""
from pathlib import Path
import hashlib
import os
import re
import shlex
import subprocess
import sys
import tempfile

root = Path(sys.argv[1])
data = Path(sys.argv[2]).read_bytes()
src = (root/'sound/soc/mediatek/mt6768/jd-p10-aw.c').read_text()
sha=src.split('static const u8 acf_sha256[] = {')[1].split('};')[0]
if hashlib.sha256(data).digest()!=bytes(int(v,16) for v in re.findall('0x[0-9a-f]{2}',sha)):
    raise ValueError('requires the stock A1901 ACF')
pairs = data[1280:1356]+data[1916:1992]
if data[1420:1422]!=data[2056:2058] or data[1420:1422]!=b'\1\0':
    raise ValueError('unexpected Off records')
pre = r'''
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <assert.h>
typedef unsigned char u8;
typedef unsigned int u32;
struct firmware {unsigned int size; const u8 *data;};
struct dev {int *of_node;};
struct adapter {int nr;};
struct i2c_client {struct dev dev; struct adapter *adapter; unsigned int addr;};
struct i2c_device_id {int unused;};
static const u8 music[] = {MUSIC_BYTES};
static const u8 payload[] = {ACF_BYTES};
static struct firmware fake={sizeof(payload),payload};
static int count, reads, fail, fail2, bad_id, nofw, corrupt, log_off, capable=1;
static int req,rel;
static unsigned int trace[512];
#define DEFINE_MUTEX(x) int x
#define mutex_lock(x) assert(++*(x)==1)
#define mutex_unlock(x) assert(--*(x)==0)
#define pr_err(...) log_off++
#define dev_info(...) ((void)0)
#define I2C_FUNC_SMBUS_BYTE_DATA 1
#define i2c_check_functionality(a,b) (capable)
#define of_property_read_u32(node,key,out) (*(out)=*(node),0)
#define request_firmware_direct(ptr,name,dev) (req++,*(ptr)=&fake,nofw?-ENOENT:0)
#define release_firmware(fw) (rel++)
static int i2c_smbus_read_byte_data(struct i2c_client *c,int reg) {
    assert(!reg); reads++;
    return c->addr==bad_id?0x75:0x76;
}
static int i2c_smbus_write_byte_data(struct i2c_client *c,int reg,int val) {
    assert(count<512);
    trace[count++]=(c->addr<<16)|(reg<<8)|val;
    return count==fail || count==fail2 ? -EIO:0;
}
static int verify_acf(const struct firmware *fw) {
    return corrupt || fw->size!=sizeof(payload)?-EBADMSG:0;
}
'''
pre=pre.replace('ACF_BYTES',','.join(map(str,data))).replace('MUSIC_BYTES',','.join(map(str,pairs)))
body=src[src.index('static DEFINE_MUTEX'):src.index('static int verify_acf')]+src[src.index('static int identify'):src.index('static const struct of_device_id')]
test=r'''
#define event jd_p10_aw_event
int main(void) {
    struct adapter bus={7};
    int a=0,b=2;
    struct i2c_client x={{&a},&bus,0x58},y={{&b},&bus,0x5a};
    assert(event(true)==-ENODEV);
    bus.nr=6; assert(jd_aw_probe(&x,NULL)==-ENODEV);
    bus.nr=7; a=2; assert(jd_aw_probe(&x,NULL)==-ENODEV);
    a=0; capable=0; assert(jd_aw_probe(&x,NULL)==-ENODEV);
    capable=1; assert(!reads && !count);
    assert(!jd_aw_probe(&x,NULL));
    assert(jd_aw_probe(&x,NULL)==-EBUSY && event(true)==-ENODEV);
    bad_id=0x5a; assert(jd_aw_probe(&y,NULL)==-ENODEV);
    bad_id=0; assert(!jd_aw_probe(&y,NULL));
    nofw=1; assert(event(true)==-ENOENT); nofw=0;
    corrupt=1; assert(event(true)==-EBADMSG); corrupt=0;
    bad_id=0x58; assert(event(true)==-ENODEV); bad_id=0;
    assert(!count && !event(false));
    assert(!event(true) && playing && dirty && count==78);
    assert(trace[0]==0x5800aa && trace[1]==0x5a00aa);
    for(int j=0;j<76;j++) {
        unsigned want=((j<38?0x58:0x5a)<<16)|(music[2*j]<<8)|music[2*j+1];
        assert(trace[2+j]==want);
    }
    assert(!event(true) && count==78);
    assert(!event(false) && count==80 && trace[78]==0x580100 && trace[79]==0x5a0100);
    assert(!event(false) && count==80);
    for(int j=1;j<=78;j++) {
        count=0; fail=j;
        assert(event(true)==-EIO && !playing && !dirty && count==j+2);
        assert(trace[j]==0x580100 && trace[j+1]==0x5a0100);
    }
    for(int j=79;j<=80;j++) {
        count=0; fail=j;
        assert(!event(true));
        assert(event(false)==-EIO && !playing && dirty && count==80);
        fail=81; assert(event(true)==-EIO && count==82 && dirty);
        fail=0; assert(!event(false) && !dirty && count==84);
    }
    count=0; fail=2; fail2=3;
    assert(event(true)==-EIO && dirty && count==4 && log_off==5);
    assert(!event(false) && !dirty);
    assert(!event(true) && !jd_aw_remove(&x) && !dirty);
    assert(event(true)==-ENODEV);
    assert(!jd_aw_probe(&x,NULL) && !event(true));
    jd_aw_shutdown(&x);
    assert(event(true)==-ENODEV && !dirty && req==rel+1);
    puts("PASS board/ID/firmware gates, exact 80 writes, 80 faults, sticky Off, rollback, detach and shutdown");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=str(Path(tmp)/'test-aw')
    subprocess.run(shlex.split(os.environ.get('HOSTCC','cc'))+
                   ['-std=c11','-Wall','-Werror','-x','c','-','-o',exe],
                   input=pre+body+test,text=True,check=True)
    subprocess.run([exe],check=True)
