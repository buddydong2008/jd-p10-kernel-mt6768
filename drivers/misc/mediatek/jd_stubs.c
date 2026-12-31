/* JD_P10: satisfy vendor-project symbols whose drivers are excluded */
#include <linux/types.h>
#include "ccu/inc/ccu_inc.h"
int get_huaqin_pcba_config(void) { return 0; }
int nvt_update_firmware(void) { return 0; }
int usb3_switch_set(void) { return 0; }
int mtk_typec_switch_register(void) { return 0; }
int mtk_typec_switch_unregister(void) { return 0; }
#ifndef CONFIG_MTK_CCU
/* The built-in ISP treats a zero tick pair as no CCU time sample. */
void ccu_get_timestamp(uint32_t *low, uint32_t *high)
{
	*low = 0;
	*high = 0;
}
#endif
void met_tag_oneshot(void) { }
