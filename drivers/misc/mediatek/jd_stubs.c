/* JD_P10: satisfy vendor-project symbols whose drivers are excluded */
#include <linux/types.h>
int get_huaqin_pcba_config(void) { return 0; }
int nvt_update_firmware(void) { return 0; }
int usb3_switch_set(void) { return 0; }
int mtk_typec_switch_register(void) { return 0; }
int mtk_typec_switch_unregister(void) { return 0; }
unsigned long long ccu_get_timestamp(void) { return 0; }
void met_tag_oneshot(void) { }
