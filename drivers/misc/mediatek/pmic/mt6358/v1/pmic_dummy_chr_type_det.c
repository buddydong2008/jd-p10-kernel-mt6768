/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2016 MediaTek Inc.
 */


#include <generated/autoconf.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/sched.h>
#include <linux/spinlock.h>
#include <linux/interrupt.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/kthread.h>
//#include <linux/pm_wakeup.h>
#include <linux/device.h>
#include <linux/kdev_t.h>
#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/platform_device.h>
#include <linux/syscalls.h>
#include <linux/sched.h>
#include <linux/writeback.h>
#include <linux/seq_file.h>
#include <linux/power_supply.h>
#include <linux/time.h>
#include <linux/uaccess.h>
#include <linux/reboot.h>

#include <mt-plat/v1/mtk_battery.h>
#include <mt-plat/upmu_common.h>
#include <mach/upmu_sw.h>
#include <mach/upmu_hw.h>
#include <mt-plat/mtk_boot.h>
#include <mt-plat/v1/charger_type.h>
#include <mt-plat/v1/charger_class.h>

#define __SW_CHRDET_IN_PROBE_PHASE__

static enum charger_type g_chr_type;
#ifdef __SW_CHRDET_IN_PROBE_PHASE__
static struct work_struct chr_work;
#endif

#if defined(CONFIG_CHARGER_SGM41516D)
static struct charger_device *primary_charger;
static int first_connect;
#endif

static DEFINE_MUTEX(chrdet_lock);

static struct power_supply *chrdet_psy;
static int chrdet_inform_psy_changed(enum charger_type chg_type,
				bool chg_online)
{
	int ret = 0;
	union power_supply_propval propval;

	pr_debug("charger type: %s: online = %d, type = %d\n",
		__func__, chg_online, chg_type);

	/* Inform chg det power supply */
	if (chg_online) {
		propval.intval = chg_online;
		ret = power_supply_set_property(chrdet_psy,
			POWER_SUPPLY_PROP_ONLINE, &propval);
		if (ret < 0)
			pr_debug("%s: psy online failed, ret = %d\n",
				__func__, ret);

		propval.intval = chg_type;
		ret = power_supply_set_property(chrdet_psy,
			POWER_SUPPLY_PROP_CHARGE_TYPE, &propval);
		if (ret < 0)
			pr_debug("%s: psy type failed, ret = %d\n",
				__func__, ret);

		return ret;
	}

	propval.intval = chg_type;
	ret = power_supply_set_property(chrdet_psy,
		POWER_SUPPLY_PROP_CHARGE_TYPE, &propval);
	if (ret < 0)
		pr_debug("%s: psy type failed, ret(%d)\n",
			__func__, ret);

	propval.intval = chg_online;
	ret = power_supply_set_property(chrdet_psy,
		POWER_SUPPLY_PROP_ONLINE, &propval);
	if (ret < 0)
		pr_debug("%s: psy online failed, ret(%d)\n",
			__func__, ret);
	return ret;
}


#if defined(CONFIG_JD_P10_USB_CHRDET) && defined(CONFIG_CHARGER_SGM415XX)
#include <linux/jd_p10_cable.h>

/*
 * K222: BC1.2 USB-ready gate, called by SGM4154x immediately before a
 * real attach-triggered DPDM detection (not from the USB_TYPE getter or
 * any uevent path). There is deliberately no one-shot latch: every
 * detection invocation performs the bounded wait, so a detach/retry
 * cannot consume or inherit a stale "first connect" flag. The 200 ms
 * settle delay precedes the boot_mode check and runs in every mode,
 * matching OEM hw_charging_get_charger_type @0xffffff8008628bf8.
 */
void jd_p10_bc11_ready_gate(void)
{
	int boot_mode;
	int timeout = 200;

	boot_mode = get_boot_mode();
	pr_info("JD_K222 bc11 ready gate boot_mode = %d\n", boot_mode);
	msleep(200);
	if (boot_mode != RECOVERY_BOOT) {
		if (is_usb_rdy()) {
			pr_info("JD_K222 CDP, pass\n");
		} else {
			while (!is_usb_rdy() && timeout > 0) {
				msleep(100);
				timeout--;
			}
			if (timeout == 0)
				pr_info("JD_K222 CDP, timeout\n");
			else
				pr_info("JD_K222 CDP, free\n");
		}
	}
}

/* Sleepable. Preserve errors for the manager, never for the legacy enum. */
int jd_p10_source_type(void)
{
	struct charger_device *primary;
	int type;

	/* P0: a fresh lookup also works after a deferred I2C probe. */
	primary = get_charger_by_name("primary_chg");
	if (!primary)
		return -ENODEV;
	mutex_lock(&primary->ops_lock);
	type = charger_dev_get_ext_chgtyp(primary);
	mutex_unlock(&primary->ops_lock);
	put_device(&primary->dev);

	return type;
}
#endif

int hw_charging_get_charger_type(void)
{
#if defined(CONFIG_CHARGER_SGM415XX)
#ifdef CONFIG_JD_P10_USB_CHRDET
	int type;

	/* K222: pure cached read; the ready gate lives in sgm_dpdm_detect(). */
	type = jd_p10_source_type();
#else
	struct charger_device *primary;
	int type;

	/* P0: a fresh lookup also works after a deferred I2C probe. */
	primary = get_charger_by_name("primary_chg");
	if (!primary)
		return CHARGER_UNKNOWN;
	mutex_lock(&primary->ops_lock);
	type = charger_dev_get_ext_chgtyp(primary);
	mutex_unlock(&primary->ops_lock);
	put_device(&primary->dev);

#endif
	/* K215: OEM hw_charging_get_charger_type @0xffffff8008628bf8 returns
	 * charger_dev_get_ext_chgtyp() unchanged, including NONSTANDARD_CHARGER
	 * (BC1.2 REG08=0xa0, type 3). Only lookup/transport errors fold to
	 * CHARGER_UNKNOWN; the old 1/2/4 filter dropped valid NONSTANDARD chargers.
	 */
	if (type < 0)
		return CHARGER_UNKNOWN;
	return type;
#elif !defined(CONFIG_CHARGER_SGM41516D)
	return STANDARD_HOST;
#else
	enum charger_type chr_type;
	int timeout = 200;
	int boot_mode = get_boot_mode();

	pr_info("hw_bc11_init boot_mode = %d\n", boot_mode);

	msleep(200);
	if (boot_mode != RECOVERY_BOOT) {
		if (first_connect == true) {
			if (is_usb_rdy() == false) {
				while (is_usb_rdy() == false && timeout > 0) {
					msleep(100);
					timeout--;
				}
				if (timeout == 0)
					pr_info("CDP, timeout\n");
				else
					pr_info("CDP, free\n");
			} else
				pr_info("CDP, pass\n");
			first_connect = false;
		}
	}
	chr_type = charger_dev_get_ext_chgtyp(primary_charger);
	return chr_type;
#endif
}

/*****************************************************************************
 * Charger Detection
 ******************************************************************************/
void __attribute__((weak)) mtk_pmic_enable_chr_type_det(bool en)
{
}

void do_charger_detect(void)
{
#ifdef CONFIG_CHARGER_SGM415XX
	/* No cached MTK supply or IRQ producer in passive mode. */
	return;
#endif
	if (!mt_usb_is_device()) {
		g_chr_type = CHARGER_UNKNOWN;
		pr_debug("charger type: UNKNOWN, Now is usb host mode. Skip detection!!!\n");
		return;
	}

	mutex_lock(&chrdet_lock);

	if (pmic_get_register_value(PMIC_RGS_CHRDET)) {
		pr_info("charger type: charger IN\n");
		g_chr_type = hw_charging_get_charger_type();
		chrdet_inform_psy_changed(g_chr_type, 1);
	} else {
		pr_info("charger type: charger OUT\n");
		g_chr_type = CHARGER_UNKNOWN;
		chrdet_inform_psy_changed(g_chr_type, 0);
	}

	mutex_unlock(&chrdet_lock);
}



/*****************************************************************************
 * PMIC Int Handler
 ******************************************************************************/
void chrdet_int_handler(void)
{
	/*
	 * pr_info("[chrdet_int_handler]CHRDET status = %d....\n",
	 *	pmic_get_register_value(PMIC_RGS_CHRDET));
	 */
#ifdef CONFIG_MTK_KERNEL_POWER_OFF_CHARGING
	if (!pmic_get_register_value(PMIC_RGS_CHRDET)) {
		int boot_mode = 0;

		boot_mode = get_boot_mode();

		if (boot_mode == KERNEL_POWER_OFF_CHARGING_BOOT ||
		    boot_mode == LOW_POWER_OFF_CHARGING_BOOT) {
			pr_info("[%s] Unplug Charger/USB\n", __func__);
#ifndef CONFIG_TCPC_CLASS
			orderly_poweroff(true);
#else
			return;
#endif
		}
	}
#endif
	do_charger_detect();
}


/************************************************
 * Charger Probe Related
 ************************************************/
#ifdef __SW_CHRDET_IN_PROBE_PHASE__
static void do_charger_detection_work(struct work_struct *data)
{
	if (pmic_get_register_value(PMIC_RGS_CHRDET))
		do_charger_detect();
}
#endif

static int __init pmic_chrdet_init(void)
{
#ifdef CONFIG_CHARGER_SGM415XX
	/*
	 * K106 or the bench TCPC owns USB. The MTK supply can disappear
	 * on TCPC defer, and writing CHARGE_TYPE also controls MUSB.
	 * Query via the SGM supply instead of installing a second producer.
	 */
	pr_info("JD P10 P0: passive charger detection, no PMIC USB publisher\n");
	return 0;
#endif
	mutex_init(&chrdet_lock);
	chrdet_psy = power_supply_get_by_name("charger");
	if (!chrdet_psy) {
		pr_debug("%s: get power supply failed\n", __func__);
		return -EINVAL;
	}

#if defined(CONFIG_CHARGER_SGM41516D)
	primary_charger = get_charger_by_name("primary_chg");
	if (!primary_charger) {
		pr_debug("%s: get primary charger device failed\n", __func__);
		return -EINVAL;
	}
	first_connect = true;
#endif

#ifdef __SW_CHRDET_IN_PROBE_PHASE__
	/* do charger detect here to prevent HW miss interrupt*/
	INIT_WORK(&chr_work, do_charger_detection_work);
	schedule_work(&chr_work);
#endif

	pmic_register_interrupt_callback(INT_CHRDET_EDGE, chrdet_int_handler);
	pmic_enable_interrupt(INT_CHRDET_EDGE, 1, "PMIC");

	return 0;
}

late_initcall(pmic_chrdet_init);
