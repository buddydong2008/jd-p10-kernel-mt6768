/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_JD_P10_CABLE_H
#define _LINUX_JD_P10_CABLE_H

#include <linux/types.h>

#if defined(CONFIG_JD_P10_USB_CHRDET) && defined(CONFIG_CHARGER_SGM415XX)
/* P0 only. State is negative while sampling failed or has not settled. */
int jd_p10_cable_state(void);
int jd_p10_source_type(void);
#if CONFIG_MTK_GAUGE_VERSION == 30
/* Last gauge value in tenths of a degree. No device access. */
int jd_p10_cached_tbat(void);
#endif
void jd_p10_charger_kick(void);
#ifdef CONFIG_JD_P10_P0_SUPPLIES
void jd_p10_publish(int cable, int type, bool polling, bool session);
#endif
#endif

#if defined(CONFIG_JD_P10_USB_CHRDET) || defined(CONFIG_TCPC_HUSB311)
/* P0 stable CHRDET or P1 sink VBUS. False before sampling and at teardown. */
bool jd_p10_cable_present(void);
#endif

#endif
