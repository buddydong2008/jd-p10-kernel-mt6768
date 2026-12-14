"""Exercise the actual legacy entry points with unavailable P0 hardware."""
from pathlib import Path
import os, sys, shlex, subprocess, tempfile

root = Path(sys.argv[1])
base = root/'drivers/power/supply/mediatek'
src = (base/'charger/mtk_charger.c').read_text()
bat = (base/'battery/mtk_battery.c').read_text()

def func(text, name):
    i = text.index(name)
    return text[i:text.index('\n}', i)+2]

assert 'rc = charger_manager_set_prop_system_temp_level(val->intval);' in func(bat,'static int battery_set_property(')
pre = r'''
#include <stdbool.h>
#include <errno.h>
#include <assert.h>
#define IS_ENABLED(x) (x)
#define CONFIG_CHARGER_SGM415XX 1
#define pr_err(...) ((void)0)
#define chr_err(...) ((void)0)
enum { MAIN_CHARGER, SLAVE_CHARGER, TOTAL_CHARGER, TEMP_T3_TO_T4,
 POWER_SUPPLY_TYPE_USB_HVDCP, POWER_SUPPLY_TYPE_USB_HVDCP_3, POWER_SUPPLY_TYPE_USB_DCP,
 PCBA_J15S_MP_CN };
struct charger_data { int thermal_input_current_limit; };
struct sw_jeita_data { int sm; };
struct supply { struct desc { int type; } *desc; };
struct charger_manager {
 struct { bool parallel_vbus; } data;
 struct supply *usb_psy;
 struct charger_data chg1_data,chg2_data;
 struct sw_jeita_data sw_jeita;
 int system_temp_level,system_temp_level_max;
 bool swjeita_enable_dual_charging;
};
static struct charger_manager *pinfo;
static int thermal_mitigation_qc2_cn[4], thermal_mitigation_qc3_cn[4],
 thermal_mitigation_dcp_cn[4], thermal_mitigation_qc2[4],
 thermal_mitigation_qc3[4], thermal_mitigation_dcp[4], pcba_to_thermal;
static bool thermal_is_500;
#define get_huaqin_pcba_config() (assert(0),0)
#define _mtk_charger_change_current_setting(x) assert(0)
#define _wake_up_charger(x) assert(0)
#define mtk_pe20_get_is_enable(x) false
#define mtk_pe20_get_is_connect(x) false
'''
post = r'''
int main(void) {
 struct charger_manager info = {.system_temp_level=2,.system_temp_level_max=3};
 struct supply usb = {0};
 assert(charger_manager_set_prop_system_temp_level(3)==-ENODEV);
 pinfo=&info;
 info.data.parallel_vbus=true;
 info.chg1_data.thermal_input_current_limit=91;
 info.chg2_data.thermal_input_current_limit=92;
 for (int i=0;i<2;i++) {
#ifdef CONFIG_CHARGER_SGM415XX
  int err=-EOPNOTSUPP;
#else
  int err=-ENODEV;
  if(i) break;
#endif
  info.usb_psy=i ? &usb : NULL;
  assert(charger_manager_set_prop_system_temp_level(3)==err);
  assert(_charger_manager_set_input_current_limit(&info,TOTAL_CHARGER,100)==err);
  assert(info.system_temp_level==2 && !thermal_is_500);
  assert(info.chg1_data.thermal_input_current_limit==91);
  assert(info.chg2_data.thermal_input_current_limit==92);
 }
}
'''
code = pre + src[src.index('#define DUAL_CHG_VOLT_PD'):src.index('int charger_manager_set_input_current_limit(')] + func(src,'int charger_manager_set_prop_system_temp_level(') + post
with tempfile.TemporaryDirectory() as t:
    binary = t+'/thermal'
    for case in (code, code.replace('#define CONFIG_CHARGER_SGM415XX 1','')):
        subprocess.run(shlex.split(os.environ.get('CC','cc')) + ['-include','stddef.h','-DENOTSUPP=524','-std=c11','-x','c','-','-o',binary],input=case.encode(),check=True)
        subprocess.run([binary],check=True)
print('PASS missing manager/supply, passive mode, no mutation, battery error propagation')
