/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_JD_P10_CABLE_H
#define _LINUX_JD_P10_CABLE_H

#include <linux/types.h>

#if defined(CONFIG_JD_P10_USB_CHRDET) || defined(CONFIG_TCPC_HUSB311)
/* P0 stable CHRDET or P1 sink VBUS. False before sampling and at teardown. */
bool jd_p10_cable_present(void);
#endif

#endif
