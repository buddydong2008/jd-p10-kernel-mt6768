"""Extract the K117 callbacks and run them on fake buses, no target needed."""
from pathlib import Path
import os, shlex, subprocess, sys, tempfile

root = Path(sys.argv[1])
tc = root/'drivers/misc/mediatek/typec/tcpc'
hu = (tc/'tcpc_husb311.c').read_text()
alert = (tc/'tcpci_alert.c').read_text()
id_src = (tc/'husb311_p10_id.c').read_text()
sgm = (root/'drivers/power/supply/mediatek/charger/sgm4154x.c').read_text()


def fn(src, name):
    i = src.index(name+'(')
    return src[src.rindex('\n',0,i)+1:src.index('\n}',i)+2]+'\n'


pre = r'''
#include <stdio.h>
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint8_t u8;
#define ARRAY_SIZE(x) (sizeof(x)/sizeof(*(x)))
#define BIT(i) (1<<(i))
#define pr_info(...) ((void)0)
#define pr_warn_ratelimited(...) ((void)0)
#define TCPC_INFO(...) ((void)0)
#define usleep_range(a,b) ((void)0)
#define CONFIG_TCPC_VSAFE0V_DETECT_IC
#define CONFIG_TYPEC_CAP_NORP_SRC
#define TCPC_FLAGS_CHECK_RA_DETACHE 16
#define TCPC_FLAGS_LPM_WAKEUP_WATCHDOG 8
#define TCPC_V10_REG_ROLE_CTRL 0x1a
#define TCPC_V10_REG_FAULT_STATUS 0x1f
#define TCPC_V10_REG_FAULT_STATUS_MASK 0x15
#define TCPC_V10_REG_FAULT_STATUS_VCONN_OV 128
#define TYPEC_CC_RP 1
struct tcpc_device { int tcpc_flags; };
struct husb311_chip { int chip_id; };
struct i2c_client {int unused;};
struct sgm4154x {int unused;};
static struct husb311_chip mock_chip;
#define tcpc_get_dev_data(x) (&mock_chip)
static int n,fail,regs[48],vals[48],short_io,change;
static int bus(int r,int v) {
    regs[n]=r;vals[n]=v;return (++n==fail)?-EIO:0;
}
#define husb311_i2c_write8(t,r,v) bus(r,v)
#define husb311_i2c_write16(t,r,v) bus(r,v)
#define husb311_i2c_read8(t,r) (bus(r,-1)?-EIO:0xff)
#define husb311_software_reset(t) bus(0xa0,1)
#define husb311h_set_clock_gating(t,en) bus(-1,en)
#define husb311_alert_status_clear(t,m) bus(-2,m)
#define husb311_init_power_status_mask(t) bus(0x14,4)
#define husb311_init_alert_mask(t) bus(0x12,0x67f)
#define tcpci_fault_status_clear husb311_fault_status_clear
static int tcpci_get_fault_status(struct tcpc_device *t,u8 *b) {
    *b=0x80; return bus(0x1f,-1);
}
static int i2c_smbus_read_i2c_block_data(struct i2c_client *c,u8 r,int len,u8 *b) {
    assert(len==1);
    if(bus(r,-1))return short_io?0:-ENXIO;
    *b=r+(n==change);return 1;
}
static int sgm_read_locked(struct sgm4154x *s,u8 r) {
    if(bus(r,-1))return -EREMOTEIO;
    return r+(n==change);
}
'''
macros = ''.join(l+'\n' for l in (tc/'inc/husb311h.h').read_text().splitlines()
                 if l.startswith('#define HUSB311H_REG_'))
body = ''.join(fn(hu, k) for k in ['husb311_init_rt_mask','husb311_init_fault_mask',
       'husb311_tcpc_init','husb311_enable_vsafe0v_detect','husb311_set_low_power_mode',
       'husb311_fault_status_vconn_ov','husb311_fault_status_clear'])
body += fn(alert,'tcpci_alert_fault')+fn(id_src,'p10_port_sample')+fn(sgm,'sgm_limit_sample')
tests = r'''
int main(void) {
    struct tcpc_device t={0};
    int init[]={0x9e,0x1a,0xa1,0xa2,0xa3,0x95,-1,-2,0x14,0x12,0x15,0x99,0x9b};
    int values[]={0x8f,10,10,4,330,1,1,-1,4,0x67f,0x82,3,0x38};
    for(int did=0;did<2;did++)for(int reset=0;reset<2;reset++) {
        mock_chip.chip_id=did;
        t.tcpc_flags=did?0x1808:0x1899;
        values[11]=did?3:0x23;
        for(fail=0;fail<=12+did;fail++) {
            n=0;
            assert(husb311_tcpc_init(&t,reset)==(fail?-EIO:0));
            if(fail){assert(n==fail);continue;}
            int j=0;
            if(reset)assert(regs[j++]==0xa0);
            for(int i=!did;i<13;i++) {
                if(reset && init[i]==-1)continue;
                assert(regs[j]==init[i] && vals[j]==values[i]);j++;
            }
            assert(j==n);
        }
    }
    for(fail=0;fail<=4;fail++){
        n=0;assert(tcpci_alert_fault(&t)==(fail?-EIO:0));
        assert(n==(fail?fail:4));
        if(!fail)assert(vals[2]==0xdf && vals[3]==128);
        for(int en=0;en<2;en++){
            n=0;assert(husb311_set_low_power_mode(&t,en,2)==(fail?-EIO:0));
            assert(n==(fail?fail:4));
            if(!fail)assert(regs[3]==0x90 && vals[3]==(en?14:7));
        }
    }
    int a[]={26,29,30,151},b[]={8,10,0,1,2,4,6,13,15};
    u8 buf[9];
    for(int s=0;s<2;s++){
        int len=s?9:4;
        for(int mode=0;mode<3;mode++)for(int i=1;i<=2*len;i++){
            short_io=mode==1;change=mode==2?i:0;fail=change?0:i;n=0;
            int rv=s?sgm_limit_sample(NULL,buf):p10_port_sample(NULL,buf);
            assert(rv==(change?-EAGAIN:s?-EREMOTEIO:short_io?-EIO:-ENXIO));
            assert(n==(change && i<=len?2*len+1-i:i));
        }
        fail=change=n=0;
        assert(!(s?sgm_limit_sample(NULL,buf):p10_port_sample(NULL,buf)));
        assert(n==2*len);
        for(int i=0;i<len;i++)assert(regs[i]==(s?b:a)[i] && regs[n-1-i]==regs[i]);
    }
    puts("PASS DID/reset x4, 50 init stops, low power and fault errors, two-pass allowlists and unstable reads");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = tmp+'/port'
    subprocess.run(shlex.split(os.environ.get('HOSTCC','cc'))+
                   ['-std=c11','-Wall','-Werror','-x','c','-','-o',exe],
                   input=pre+macros+body+tests,text=True,check=True)
    subprocess.run([exe],check=True)
