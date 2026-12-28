/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2021 MediaTek Inc.
*/

#include <generated/autoconf.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/sched.h>
#include <linux/spinlock.h>
#include <linux/interrupt.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/kthread.h>
#include <linux/device.h>
#include <linux/pm_wakeup.h>
#include <linux/kdev_t.h>
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/platform_device.h>
#include <linux/proc_fs.h>
#include <linux/syscalls.h>
#include <linux/sched.h>
#include <linux/writeback.h>
#include <linux/seq_file.h>
#include <linux/power_supply.h>
#include <linux/time.h>
#include <linux/uaccess.h>
#include <linux/reboot.h>
#include <linux/jd_p10_cable.h>

#include <mt-plat/upmu_common.h>
#include <mach/upmu_sw.h>
#include <mach/upmu_hw.h>
#include <mt-plat/mtk_boot.h>
#include <mt-plat/v1/charger_type.h>
#include <mt-plat/v1/mtk_charger.h>
#include <pmic.h>
#include <tcpm.h>
#include "../../../../misc/mediatek/typec/tcpc/inc/tcpci_core.h"
#include "mtk_charger_intf.h"

int check_cable_in;
struct tag_bootmode {
	u32 size;
	u32 tag;
	u32 bootmode;
	u32 boottype;
};

#ifdef CONFIG_MTK_REVERSE_CHG_ENABLE
#define REVERSE_CHG_SOURCE				0X01
#define REVERSE_CHG_SINK				0X02
#define REVERSE_CHG_DRP					0X03
#define REVERSE_CHG_TEST				0X04
struct pinctrl *reverse_pinctrl;
struct pinctrl_state *reverse_enable;
struct pinctrl_state *reverse_disable;
int dpdm_disshort;
int reverse_gpio;
int reverse_flage;
extern int is_otg;
#endif

#ifdef CONFIG_EXTCON_USB_CHG
struct usb_extcon_info {
	struct device *dev;
	struct extcon_dev *edev;

	unsigned int vbus_state;
	unsigned long debounce_jiffies;
	struct delayed_work wq_detcable;
};

static const unsigned int usb_extcon_cable[] = {
	EXTCON_USB,
	EXTCON_USB_HOST,
	EXTCON_NONE,
};
#endif
extern bool usb_otg;
extern enum hvdcp_status hvdcp_type_tmp;
int call_mode = -1;
uint8_t  typec_cc_orientation;


void __attribute__((weak)) fg_charger_in_handler(void)
{
	pr_notice("%s not defined\n", __func__);
}

#if 0
struct chg_type_info {
	struct device *dev;
	struct charger_consumer *chg_consumer;
	struct tcpc_device *tcpc_dev;
	struct notifier_block pd_nb;
	bool tcpc_kpoc;
	/* Charger Detection */
	struct mutex chgdet_lock;
	bool chgdet_en;
	atomic_t chgdet_cnt;
	wait_queue_head_t waitq;
	struct task_struct *chgdet_task;
	struct workqueue_struct *pwr_off_wq;
	struct work_struct pwr_off_work;
	struct workqueue_struct *chg_in_wq;
	struct work_struct chg_in_work;
	bool ignore_usb;
	bool plugin;
	bool bypass_chgdet;
#ifdef CONFIG_MACH_MT6771
	struct power_supply *chr_psy;
	struct notifier_block psy_nb;
#endif
};

#endif

#ifdef CONFIG_FPGA_EARLY_PORTING
/*  FPGA */
int hw_charging_get_charger_type(void)
{
	return STANDARD_HOST;
}

#else

/* EVB / Phone */
static const char * const mtk_chg_type_name[] = {
	"Charger Unknown",
	"Standard USB Host",
	"Charging USB Host",
	"Non-standard Charger",
	"Standard Charger",
	"Apple 2.1A Charger",
	"Apple 1.0A Charger",
	"Apple 0.5A Charger",
	"Wireless Charger",
};

static void dump_charger_name(enum charger_type type)
{
	switch (type) {
	case CHARGER_UNKNOWN:
	case STANDARD_HOST:
	case CHARGING_HOST:
	case NONSTANDARD_CHARGER:
	case STANDARD_CHARGER:
	case APPLE_2_1A_CHARGER:
	case APPLE_1_0A_CHARGER:
	case APPLE_0_5A_CHARGER:
		pr_info("%s: charger type: %d, %s\n", __func__, type,
			mtk_chg_type_name[type]);
		break;
	default:
		pr_info("%s: charger type: %d, Not Defined!!!\n", __func__,
			type);
		break;
	}
}

#if 0
/* Power Supply */
struct mt_charger {
	struct device *dev;
	struct power_supply_desc chg_desc;
	struct power_supply_config chg_cfg;
	struct power_supply *chg_psy;
	struct power_supply_desc ac_desc;
	struct power_supply_config ac_cfg;
	struct power_supply *ac_psy;
	struct power_supply_desc usb_desc;
	struct power_supply_config usb_cfg;
	struct power_supply *usb_psy;
	struct chg_type_info *cti;
	bool chg_online; /* Has charger in or not */
	enum charger_type chg_type;
};
#endif

#ifdef CONFIG_MTK_REVERSE_CHG_ENABLE
void reverse_charger(bool en)
{
	int gpio_state;
	static struct charger_device *primary_charger;
	struct tcpc_device *tcpc = tcpc_dev_get_by_name("type_c_port0");

	primary_charger = get_charger_by_name("primary_chg");
	pr_err("dhx---is otg : %d\n", is_otg);
	if (en) {
		reverse_flage = 1;
		charger_dev_enable_otg(primary_charger, false);
		msleep(1000);
		pinctrl_select_state(reverse_pinctrl, reverse_enable);
		gpio_state = gpio_get_value(reverse_gpio);
		pr_err("dhx-- short DM/DM gpio: %d\n", gpio_state);
		dpdm_disshort = 1;
		msleep(1000);
		if (is_otg == 1)
			charger_dev_enable_otg(primary_charger, true);
		if (tcpc)
			tcpc->ops->set_role(tcpc, REVERSE_CHG_SOURCE);
	} else {
		// reverse_flage = 1;
		// msleep(200);
		pinctrl_select_state(reverse_pinctrl, reverse_disable);
		dpdm_disshort = 0;
		gpio_state = gpio_get_value(reverse_gpio);
		pr_err("dhx-- dis short DM/DM gpio: %d\n", gpio_state);
		charger_dev_enable_otg(primary_charger, false);
		if (tcpc)
			tcpc->ops->set_role(tcpc, REVERSE_CHG_DRP);
		// if (is_otg == 1){
		// 	pr_err("dhx---is otg\n");
		// 	charger_dev_enable_otg(primary_charger, true);
		// }
	}
	msleep(500);
	reverse_flage = 0;
}
#endif

static int mt_charger_online(struct mt_charger *mtk_chg)
{
	int ret = 0;
	int vbus = 0;
	struct device *dev = NULL;
	struct device_node *boot_node = NULL;
	struct tag_bootmode *tag = NULL;
	int boot_mode = 11;//UNKNOWN_BOOT
	dev = mtk_chg->dev;
	if (dev != NULL){
		boot_node = of_parse_phandle(dev->of_node, "bootmode", 0);
		if (!boot_node){
			chr_err("%s: failed to get boot mode phandle\n", __func__);
		}
		else {
			tag = (struct tag_bootmode *)of_get_property(boot_node,
								"atag,boot", NULL);
			if (!tag){
				chr_err("%s: failed to get atag,boot\n", __func__);
			}
			else
				boot_mode = tag->bootmode;
			of_node_put(boot_node);
		}
	}

	if (!mtk_chg->chg_online) {
// workaround for mt6768
		//boot_mode = get_boot_mode();
		if (boot_mode == KERNEL_POWER_OFF_CHARGING_BOOT ||
		    boot_mode == LOW_POWER_OFF_CHARGING_BOOT) {
			pr_notice("%s: Unplug1 Charger/USB\n", __func__);
			msleep(4000);
			vbus = battery_get_vbus();
			if (vbus > 3000) {
				pr_err("vbus is hight return\n");
				return 0;
			}
			pr_err("vbus is hight return %d\n", vbus);
			pr_notice("%s: system_state2=%d\n", __func__,
				system_state);
			machine_power_off();
		}
	}

	return ret;
}

int mt_check_cable_in(void)
{
	return check_cable_in;
}

/* Power Supply Functions */
static int mt_charger_get_property(struct power_supply *psy,
	enum power_supply_property psp, union power_supply_propval *val)
{
	struct mt_charger *mtk_chg = power_supply_get_drvdata(psy);

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = 0;
		/* Force to 1 in all charger type */
		if (mtk_chg->chg_type != CHARGER_UNKNOWN)
			val->intval = 1;
		break;
	case POWER_SUPPLY_PROP_CHARGE_TYPE:
		val->intval = mtk_chg->chg_type;
		break;
	case POWER_SUPPLY_PROP_USB_TYPE:
		switch (mtk_chg->chg_type) {
		case STANDARD_HOST:
			val->intval = POWER_SUPPLY_USB_TYPE_SDP;
			pr_info("%s: Charger Type: STANDARD_HOST\n", __func__);
			break;
		case NONSTANDARD_CHARGER:
			val->intval = POWER_SUPPLY_USB_TYPE_DCP;
			pr_info("%s: Charger Type: NONSTANDARD_CHARGER\n", __func__);
			break;
		case CHARGING_HOST:
			val->intval = POWER_SUPPLY_USB_TYPE_CDP;
			pr_info("%s: Charger Type: CHARGING_HOST\n", __func__);
			break;
		case STANDARD_CHARGER:
			val->intval = POWER_SUPPLY_USB_TYPE_DCP;
			pr_info("%s: Charger Type: STANDARD_CHARGER\n", __func__);
			break;
		case CHARGER_UNKNOWN:
			val->intval = POWER_SUPPLY_USB_TYPE_UNKNOWN;
			pr_info("%s: Charger Type: CHARGER_UNKNOWN\n", __func__);
			break;
		case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
			val->intval = call_mode;
			break;
		default:
			break;
		}
		break;
	default:
		return -EINVAL;
	}

	return 0;
}


static int mt_charger_set_property(struct power_supply *psy,
	enum power_supply_property psp, const union power_supply_propval *val)
{
	struct mt_charger *mtk_chg = power_supply_get_drvdata(psy);
	struct charger_device *chg1_dev;
	struct chg_type_info *cti;
#ifdef CONFIG_EXTCON_USB_CHG
	struct usb_extcon_info *info;
#endif

	pr_info("%s\n", __func__);

	if (!mtk_chg) {
		pr_notice("%s: no mtk chg data\n", __func__);
		return -EINVAL;
	}

	cti = mtk_chg->cti;
	if (!cti) {
		pr_notice("%s: chg_type_info not ready\n", __func__);
		return -ENODEV;
	}
#ifdef CONFIG_EXTCON_USB_CHG
	info = mtk_chg->extcon_info;
#endif

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		mtk_chg->chg_online = val->intval;
		mt_charger_online(mtk_chg);
		return 0;
	case POWER_SUPPLY_PROP_CHARGE_TYPE:
		mtk_chg->chg_type = val->intval;
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		chg1_dev = get_charger_by_name("primary_chg");
		if (!chg1_dev) {
			chr_err("%s: primary charger not found\n", __func__);
			return -ENODEV;
		}
		call_mode = val->intval*1000;
		charger_dev_set_input_current(chg1_dev, (u32)val->intval * 1000);
		put_device(&chg1_dev->dev);
		break;
	default:
		return -EINVAL;
	}

	dump_charger_name(mtk_chg->chg_type);

	if (!cti->ignore_usb) {
		/* usb */
		if ((mtk_chg->chg_type == STANDARD_HOST) ||
			(mtk_chg->chg_type == CHARGING_HOST) ||
			(mtk_chg->chg_type == NONSTANDARD_CHARGER)) {
			mt_usb_connect_v1();
		#ifdef CONFIG_EXTCON_USB_CHG
			if (info)
				info->vbus_state = 1;
		#endif
		} else {
			mt_usb_disconnect_v1();
		#ifdef CONFIG_EXTCON_USB_CHG
			if (info)
				info->vbus_state = 0;
		#endif
		}
	}

	queue_work(cti->chg_in_wq, &cti->chg_in_work);

#ifdef CONFIG_MACH_MT6771
	power_supply_changed(mtk_chg->chg_psy);
#endif
	power_supply_changed(mtk_chg->ac_psy);
	power_supply_changed(mtk_chg->usb_psy);
	power_supply_changed(mtk_chg->ac_psy);

	return 0;
}

static int mt_ac_get_property(struct power_supply *psy,
	enum power_supply_property psp, union power_supply_propval *val)
{
	struct mt_charger *mtk_chg = power_supply_get_drvdata(psy);

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = 0;
		/* Force to 1 in all charger type */
		if (mtk_chg->chg_type != CHARGER_UNKNOWN)
			val->intval = 1;
		/* Reset to 0 if charger type is USB */
		if ((mtk_chg->chg_type == STANDARD_HOST) ||
			(mtk_chg->chg_type == CHARGING_HOST))
			val->intval = 0;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int mt_usb_get_property(struct power_supply *psy,
	enum power_supply_property psp, union power_supply_propval *val)
{
	struct mt_charger *mtk_chg = power_supply_get_drvdata(psy);
	struct tcpc_device *tcpc = tcpc_dev_get_by_name("type_c_port0");
	int typec_mode = 0;
	int ret = 0;

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		if ((mtk_chg->chg_type == STANDARD_HOST) ||
			(mtk_chg->chg_type == CHARGING_HOST))
			val->intval = 1;
		else
			val->intval = 0;
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		if ((mtk_chg->chg_type == STANDARD_HOST) ||
			(mtk_chg->chg_type == CHARGING_HOST))
			val->intval = 1;
		else
			val->intval = 0;
		break;
	case POWER_SUPPLY_PROP_CURRENT_MAX:
		val->intval = 500000;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		val->intval = 5000000;
		break;
	case POWER_SUPPLY_PROP_USB_OTG:
		if (usb_otg)
			val->intval = 1;
		else
			val->intval = 0;
		break;
	case POWER_SUPPLY_PROP_TYPEC_MODE:
		if (tcpc && tcpc->ops->get_mode != NULL) {
			tcpc->ops->get_mode(tcpc, &typec_mode);
			if (typec_mode > 2 || typec_mode < 0)
				typec_mode = 0;
		}
		val->intval = typec_mode;
		break;
	case POWER_SUPPLY_PROP_TYPEC_CC_ORIENTATION:
		val->intval = typec_cc_orientation;
		break;
	case POWER_SUPPLY_PROP_REAL_TYPE:
		pr_err("dhx--hvdcp:%d\n", hvdcp_type_tmp);
		if (hvdcp_type_tmp == HVDCP_3) {
			val->intval = POWER_SUPPLY_TYPE_USB_HVDCP_3;
			break;
		} else if (hvdcp_type_tmp == HVDCP) {
			val->intval = POWER_SUPPLY_TYPE_USB_HVDCP;
			break;
		}
		switch (mtk_chg->chg_type) {
		case  STANDARD_HOST:
			val->intval = POWER_SUPPLY_TYPE_USB;
			break;
		case  CHARGING_HOST:
			val->intval = POWER_SUPPLY_TYPE_USB_CDP;
			break;
		case  STANDARD_CHARGER:
			val->intval = POWER_SUPPLY_TYPE_USB_DCP;
			break;
		default:
			val->intval = POWER_SUPPLY_TYPE_UNKNOWN;
			break;
	}
		break;
#ifdef CONFIG_MTK_REVERSE_CHG_ENABLE
	case POWER_SUPPLY_PROP_REVERSE_CHG_OTG:
		val->intval = dpdm_disshort;
		break;
	case POWER_SUPPLY_PROP_REVERSE_CHG_STATUS:
		val->intval = gpio_get_value(reverse_gpio);
		break;
#endif
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = battery_get_vbus();
		break;
	default:
		ret = -EINVAL;
		break;
	}

	if (tcpc)
		put_device(&tcpc->dev);
	return ret;
}

static int mt_chg_is_writeable(struct power_supply *psy,
				       enum power_supply_property prop)
{
	int rc;

	switch (prop) {
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		rc = 1;
		break;
	default:
		rc = 0;
		break;
	}
	return rc;
}

static int mt_usb_is_writeable(struct power_supply *psy,
				       enum power_supply_property prop)
{
	int rc;

	switch (prop) {
#ifdef CONFIG_MTK_REVERSE_CHG_ENABLE
	case POWER_SUPPLY_PROP_REVERSE_CHG_OTG:
		rc = 1;
		break;
#endif
	default:
		rc = 0;
		break;
	}
	return rc;
}

static int mt_usb_set_property(struct power_supply *psy,
	enum power_supply_property psp, const union power_supply_propval *val)
{
	switch (psp) {
#ifdef CONFIG_MTK_REVERSE_CHG_ENABLE
	case POWER_SUPPLY_PROP_REVERSE_CHG_OTG:
		if (val->intval == 1)
			reverse_charger(true);
		else
			reverse_charger(false);
		break;
#endif
	default:
		return -EINVAL;
	}

	return 0;
}

static int fake_temp;
static int mt_main_get_property(struct power_supply *psy,
	enum power_supply_property psp, union power_supply_propval *val)
{
	struct charger_device *chg1_dev;
	int vts, tchg_min, tchg_max;
	int ret = 0;
	u32 input_current_now, ibat_6360;

	chg1_dev = get_charger_by_name("primary_chg");
	if (!chg1_dev) {
		chr_err("*** Error : can't find primary charger ***\n");
		return 0;
	}

	switch (psp) {
	case POWER_SUPPLY_PROP_TYPE:
		val->intval = POWER_SUPPLY_TYPE_MAINS;
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_NOW:
		charger_dev_get_charging_current(chg1_dev, &input_current_now);
		val->intval = input_current_now;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		charger_dev_get_adc(chg1_dev, ADC_CHANNEL_IBAT, &ibat_6360, &ibat_6360);
		val->intval = -ibat_6360;
		break;
	case POWER_SUPPLY_PROP_TEMP_MAX:
		charger_dev_get_temperature(chg1_dev, &tchg_min, &tchg_max);
		if (!fake_temp)
			val->intval = tchg_max;
		else
			val->intval = fake_temp;
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		charger_dev_get_charging_current(chg1_dev, &input_current_now);
		val->intval = input_current_now;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		val->intval = 4450000;
		break;
	case POWER_SUPPLY_PROP_TEMP_MIN:
		charger_dev_get_temperature(chg1_dev, &tchg_min, &tchg_max);
		val->intval = tchg_min;
		break;
	case POWER_SUPPLY_PROP_TEMP_CONNECT:
		charger_dev_get_adc(chg1_dev, ADC_CHANNEL_TS, &vts, &vts);
		val->intval = vts;
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_SETTLED:
		charger_dev_get_input_current(chg1_dev, &input_current_now);
		val->intval = input_current_now;
		break;
	default:
		ret = -EINVAL;
		break;
	}

	put_device(&chg1_dev->dev);
	return ret;
}

static int mt_main_set_property(struct power_supply *psy,
	enum power_supply_property psp, const union power_supply_propval *val)
{
	switch (psp) {
	case POWER_SUPPLY_PROP_TEMP_MAX:
		fake_temp = val->intval;
		return 0;
	default:
		return -EINVAL;
	}

	return 0;
}

static int mt_main_is_writeable(struct power_supply *psy,
				       enum power_supply_property prop)
{
	int rc;

	switch (prop) {
	case POWER_SUPPLY_PROP_TEMP_MAX:
		rc = 1;
		break;
	default:
		rc = 0;
		break;
	}
	return rc;
}

static enum power_supply_property mt_charger_properties[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX,
};

static enum power_supply_property mt_ac_properties[] = {
	POWER_SUPPLY_PROP_ONLINE,
};

static enum power_supply_property mt_usb_properties[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_TYPEC_MODE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_USB_OTG,
	POWER_SUPPLY_PROP_TYPEC_CC_ORIENTATION,
	POWER_SUPPLY_PROP_REAL_TYPE,
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
#ifdef CONFIG_MTK_REVERSE_CHG_ENABLE
	POWER_SUPPLY_PROP_REVERSE_CHG_OTG,
	POWER_SUPPLY_PROP_REVERSE_CHG_STATUS,
#endif
};

static enum power_supply_property mt_main_properties[] = {
	POWER_SUPPLY_PROP_TYPE,
	POWER_SUPPLY_PROP_INPUT_CURRENT_NOW,
	POWER_SUPPLY_PROP_INPUT_CURRENT_SETTLED,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP_MAX,
	POWER_SUPPLY_PROP_TEMP_MIN,
	POWER_SUPPLY_PROP_TEMP_CONNECT,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX,
};

static void tcpc_power_off_work_handler(struct work_struct *work)
{
	pr_info("%s\n", __func__);
	kernel_power_off();
}

static void charger_in_work_handler(struct work_struct *work)
{
	mtk_charger_int_handler();
	fg_charger_in_handler();
}

#ifdef CONFIG_TCPC_CLASS
static void plug_in_out_handler(struct chg_type_info *cti, bool en, bool ignore)
{
	mutex_lock(&cti->chgdet_lock);
	cti->chgdet_en = en;
	cti->ignore_usb = ignore;
	cti->plugin = en;
	check_cable_in = en;
	chr_err("%s, check_cable_in: %d\n", __func__, check_cable_in);
	atomic_inc(&cti->chgdet_cnt);
	wake_up_interruptible(&cti->waitq);
skip:
	mutex_unlock(&cti->chgdet_lock);
}

static void notify_plug_out(void)
{
	union power_supply_propval propval;
	int ret;
	struct power_supply *charger_psy = power_supply_get_by_name("charger");

	if (charger_psy == NULL)
		return;
	propval.intval = CHARGER_UNKNOWN;
	ret = power_supply_set_property(charger_psy,
					POWER_SUPPLY_PROP_CHARGE_TYPE,
					&propval);
	propval.intval = !!(0);
	ret = power_supply_set_property(charger_psy,
					POWER_SUPPLY_PROP_ONLINE, &propval);
	power_supply_put(charger_psy);
}

static int pd_tcp_notifier_call(struct notifier_block *pnb,
	unsigned long event, void *data)
{
	struct tcp_notify *noti = data;
	struct chg_type_info *cti = container_of(pnb,
					struct chg_type_info, pd_nb);
	int vbus = 0;
	int ret = NOTIFY_OK;
	struct power_supply *ac_psy = NULL;
	struct power_supply *usb_psy = NULL;
	struct mt_charger *mtk_chg_ac;
	struct mt_charger *mtk_chg_usb;
	struct charger_device *primary_charger = NULL;

	ac_psy = power_supply_get_by_name("ac");
	usb_psy = power_supply_get_by_name("usb");
	if (IS_ERR_OR_NULL(usb_psy)) {
		usb_psy = NULL;
		chr_err("%s, fail to get usb_psy\n", __func__);
		ret = NOTIFY_BAD;
		goto out;
	}
	if (IS_ERR_OR_NULL(ac_psy)) {
		ac_psy = NULL;
		chr_err("%s, fail to get ac_psy\n", __func__);
		ret = NOTIFY_BAD;
		goto out;
	}

	mtk_chg_ac = power_supply_get_drvdata(ac_psy);
	if (IS_ERR_OR_NULL(mtk_chg_ac)) {
		chr_err("%s, fail to get mtk_chg_ac\n", __func__);
		ret = NOTIFY_BAD;
		goto out;
	}

	mtk_chg_usb = power_supply_get_drvdata(usb_psy);
	if (IS_ERR_OR_NULL(mtk_chg_usb)) {
		chr_err("%s, fail to get mtk_chg_usb\n", __func__);
		ret = NOTIFY_BAD;
		goto out;
	}

	primary_charger = get_charger_by_name("primary_chg");
	switch (event) {
	case TCP_NOTIFY_SINK_VBUS:
		if (tcpm_inquire_typec_attach_state(cti->tcpc_dev) ==
						   TYPEC_ATTACHED_AUDIO)
			plug_in_out_handler(cti, !!noti->vbus_state.mv, true);
		break;
	case TCP_NOTIFY_TYPEC_STATE:
		if (noti->typec_state.old_state == TYPEC_UNATTACHED &&
		    (noti->typec_state.new_state == TYPEC_ATTACHED_SNK ||
		    noti->typec_state.new_state == TYPEC_ATTACHED_CUSTOM_SRC ||
		    noti->typec_state.new_state == TYPEC_ATTACHED_NORP_SRC)) {
			pr_info("%s USB Plug in, pol = %d\n", __func__,
					noti->typec_state.polarity);
			plug_in_out_handler(cti, true, false);
		} else if ((noti->typec_state.old_state == TYPEC_ATTACHED_SNK ||
		    noti->typec_state.old_state == TYPEC_ATTACHED_CUSTOM_SRC ||
		    noti->typec_state.old_state == TYPEC_ATTACHED_NORP_SRC ||
		    noti->typec_state.old_state == TYPEC_ATTACHED_AUDIO)
			&& noti->typec_state.new_state == TYPEC_UNATTACHED) {
			if (cti->tcpc_kpoc) {
				vbus = battery_get_vbus();
				pr_info("%s KPOC Plug out, vbus = %d\n",
					__func__, vbus);
				mtk_chg_ac->chg_type = CHARGER_UNKNOWN;
				mtk_chg_usb->chg_type = CHARGER_UNKNOWN;
				power_supply_changed(ac_psy);
				power_supply_changed(usb_psy);
				if (cti->pwr_off_wq)
					queue_work_on(cpumask_first(cpu_online_mask),
						      cti->pwr_off_wq,
						      &cti->pwr_off_work);
				break;
			}
			pr_info("%s USB Plug out\n", __func__);
			notify_plug_out();
			if (primary_charger)
				charger_dev_enable_otg(primary_charger, false);
			plug_in_out_handler(cti, false, false);
		} else if (noti->typec_state.old_state == TYPEC_ATTACHED_SRC &&
			noti->typec_state.new_state == TYPEC_ATTACHED_SNK) {
			pr_info("%s Source_to_Sink\n", __func__);
			if (primary_charger)
				charger_dev_enable_otg(primary_charger, false);
			plug_in_out_handler(cti, true, true);
		}  else if (noti->typec_state.old_state == TYPEC_ATTACHED_SNK &&
			noti->typec_state.new_state == TYPEC_ATTACHED_SRC) {
			pr_info("%s Sink_to_Source\n", __func__);
			plug_in_out_handler(cti, false, true);
		}
		break;
	}
out:
	if (primary_charger)
		put_device(&primary_charger->dev);
	if (usb_psy)
		power_supply_put(usb_psy);
	if (ac_psy)
		power_supply_put(ac_psy);
	return ret;
}
#endif

static int chgdet_task_threadfn(void *data)
{
	struct chg_type_info *cti = data;
	bool attach = false;
	int ret = 0;

	pr_info("%s: ++\n", __func__);
	while (!kthread_should_stop()) {
		ret = wait_event_interruptible(cti->waitq,
						     atomic_read(&cti->chgdet_cnt) > 0 ||
						     kthread_should_stop());
		if (kthread_should_stop())
			break;
		if (ret < 0) {
			pr_info("%s: wait event been interrupted(%d)\n",
				__func__, ret);
			continue;
		}

		pm_stay_awake(cti->dev);
		mutex_lock(&cti->chgdet_lock);
		atomic_set(&cti->chgdet_cnt, 0);
		attach = cti->chgdet_en;
		mutex_unlock(&cti->chgdet_lock);

		/* K277: charger_manager_enable_chg_type_det() resolves
		 * primary_chg itself and never used cti->chg_consumer.
		 * Drop the dummy consumer whose allocation leaked a
		 * consumer_head node (and device pointer) on probe
		 * failure or remove; the old gate was always true after
		 * a successful probe because allocation failure aborted
		 * probe.
		 */
#ifdef CONFIG_MTK_EXTERNAL_CHARGER_TYPE_DETECT
		charger_manager_enable_chg_type_det(attach);
#else
		mtk_pmic_enable_chr_type_det(attach);
		/* K142: cached ext_type must refresh on Type-C attach/detach even
		 * on the PMIC dummy-detector configuration.
		 */
		charger_manager_enable_chg_type_det(attach);
#endif
		pm_relax(cti->dev);
	}
	pr_info("%s: --\n", __func__);
	return 0;
}

#ifdef CONFIG_EXTCON_USB_CHG
static void init_extcon_work(struct work_struct *work)
{
	struct delayed_work *dw = to_delayed_work(work);
	struct mt_charger *mt_chg =
		container_of(dw, struct mt_charger, extcon_work);
	struct device_node *node = mt_chg->dev->of_node;
	struct usb_extcon_info *info;

	info = mt_chg->extcon_info;
	if (!info)
		return;

	if (of_property_read_bool(node, "extcon")) {
		info->edev = extcon_get_edev_by_phandle(mt_chg->dev, 0);
		if (IS_ERR(info->edev)) {
			schedule_delayed_work(&mt_chg->extcon_work,
				msecs_to_jiffies(50));
			return;
		}
	}

	INIT_DELAYED_WORK(&info->wq_detcable, usb_extcon_detect_cable);
}
#endif

#ifdef CONFIG_MACH_MT6771
static int mt6370_psy_notifier(struct notifier_block *nb,
				unsigned long event, void *data)
{
	struct power_supply *psy = data;
	struct power_supply *type_psy = NULL;

	struct chg_type_info *cti = container_of(nb,
					struct chg_type_info, psy_nb);

	union power_supply_propval pval;
	int ret;

	if (event != PSY_EVENT_PROP_CHANGED) {
		pr_info("%s, event not equal\n", __func__);
		return NOTIFY_DONE;
	}

	if (IS_ERR_OR_NULL(cti->chr_psy)) {
		cti->chr_psy = power_supply_get_by_name("mt6370_pmu_charger");
		if (IS_ERR_OR_NULL(cti->chr_psy)) {
			pr_info("fail to get chr_psy\n");
			cti->chr_psy = NULL;
			return NOTIFY_DONE;
		}
	} else
		pr_info("%s, get mt6370 psy success, event(%d)\n", __func__, event);

	/*psy is mt6370, type_psy is charger_type psy*/
	if (psy != cti->chr_psy) {
		pr_info("power supply not equal\n");
		return NOTIFY_DONE;
	}

	type_psy = power_supply_get_by_name("charger");
	if (!type_psy) {
		pr_info("%s: get power supply failed\n",
			__func__);
		return NOTIFY_DONE;
	}

	if (event != PSY_EVENT_PROP_CHANGED) {
		pr_info("%s: get event power supply failed\n",
			__func__);
		return NOTIFY_DONE;
	}

	ret = power_supply_get_property(psy,
				POWER_SUPPLY_PROP_ONLINE, &pval);
	if (ret < 0) {
		pr_info("psy failed to get online prop\n");
		return NOTIFY_DONE;
	}

	ret = power_supply_set_property(type_psy, POWER_SUPPLY_PROP_ONLINE,
		&pval);
	if (ret < 0)
		pr_info("%s: type_psy online failed, ret = %d\n",
			__func__, ret);

	ret = power_supply_get_property(psy,
				POWER_SUPPLY_PROP_USB_TYPE, &pval);
	if (ret < 0) {
		pr_info("failed to get usb type prop\n");
		return NOTIFY_DONE;
	}

	switch (pval.intval) {
	case POWER_SUPPLY_USB_TYPE_SDP:
		pval.intval = STANDARD_HOST;
		break;
	case POWER_SUPPLY_USB_TYPE_DCP:
		pval.intval = STANDARD_CHARGER;
		break;
	case POWER_SUPPLY_USB_TYPE_CDP:
		pval.intval = CHARGING_HOST;
		break;
	default:
		pval.intval = CHARGER_UNKNOWN;
		break;
	}

	ret = power_supply_set_property(type_psy, POWER_SUPPLY_PROP_CHARGE_TYPE,
		&pval);
	if (ret < 0)
		pr_info("%s: type_psy type failed, ret = %d\n",
			__func__, ret);

	return NOTIFY_DONE;
}
#endif

#ifdef CONFIG_JD_P10_P0_SUPPLIES
/* The manager owns classification. Readers never start detection or touch I2C. */
#define JD_NO_SAMPLE (-1)
#define JD_UNPLUGGED (-2)
#define JD_SOURCE_ERROR (-3)
static DEFINE_MUTEX(jd_supply_lock);
static struct mt_charger *jd_owner;
static int jd_state = JD_NO_SAMPLE;
static u64 jd_passes;
static int jd_cable = -EAGAIN, jd_source;
static bool jd_polling, jd_session;

static int jd_classify(int cable, int type)
{
	if (cable < 0)
		return JD_NO_SAMPLE;
	if (!cable)
		return JD_UNPLUGGED;
	if (type < 0)
		return JD_SOURCE_ERROR;
	switch (type) {
	case STANDARD_HOST:
	case CHARGING_HOST:
	case STANDARD_CHARGER:
	case NONSTANDARD_CHARGER:
		return type;
	default:
		return CHARGER_UNKNOWN;
	}
}

void jd_p10_publish(int cable, int type, bool polling, bool session)
{
	int state = jd_classify(cable, type);

	mutex_lock(&jd_supply_lock);
	jd_passes++;
	jd_cable = cable;
	jd_source = type;
	jd_polling = polling;
	jd_session = session;
	if (jd_state != state) {
		WRITE_ONCE(jd_state, state);
		if (jd_owner) {
			power_supply_changed(jd_owner->chg_psy);
			power_supply_changed(jd_owner->usb_psy);
			power_supply_changed(jd_owner->ac_psy);
		}
	}
	mutex_unlock(&jd_supply_lock);
}

static ssize_t p0_session_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	ssize_t n;

	mutex_lock(&jd_supply_lock);
	n = scnprintf(buf, PAGE_SIZE,
		      "passes=%llu cable=%d source=%d polling=%d session=%d\n",
		      jd_passes, jd_cable, jd_source, jd_polling, jd_session);
	mutex_unlock(&jd_supply_lock);
	return n;
}
static DEVICE_ATTR(p0_session, 0400, p0_session_show, NULL);

static enum power_supply_property jd_online[] = { POWER_SUPPLY_PROP_ONLINE };
static enum power_supply_property jd_present[] = { POWER_SUPPLY_PROP_PRESENT };
static enum power_supply_property jd_usb_props[] = {
	POWER_SUPPLY_PROP_ONLINE, POWER_SUPPLY_PROP_USB_TYPE,
	POWER_SUPPLY_PROP_CURRENT_MAX, POWER_SUPPLY_PROP_VOLTAGE_MAX,
};
static enum power_supply_usb_type jd_usb_types[] = {
	POWER_SUPPLY_USB_TYPE_UNKNOWN, POWER_SUPPLY_USB_TYPE_SDP,
	POWER_SUPPLY_USB_TYPE_CDP, POWER_SUPPLY_USB_TYPE_DCP,
};

static int jd_get_property(struct power_supply *psy,
			   enum power_supply_property prop,
			   union power_supply_propval *val)
{
	struct mt_charger *mt = power_supply_get_drvdata(psy);
	struct charger_device *primary;
	int state = READ_ONCE(jd_state);

	if (psy->desc == &mt->main_desc) {
		if (prop != POWER_SUPPLY_PROP_PRESENT)
			return -EINVAL;
		primary = get_charger_by_name("primary_chg");
		val->intval = !!primary;
		if (primary)
			put_device(&primary->dev);
		return 0;
	}
	/* K187: tcpc PD_WAIT_BC12 queries USB_TYPE on the "charger" psy; stock
	 * mt_charger_get_property handled it, so answer for chg_desc too. */
	if (prop == POWER_SUPPLY_PROP_USB_TYPE &&
	    (psy->desc == &mt->usb_desc || psy->desc == &mt->chg_desc)) {
		switch (state) {
		case STANDARD_HOST:
			val->intval = POWER_SUPPLY_USB_TYPE_SDP;
			break;
		case CHARGING_HOST:
			val->intval = POWER_SUPPLY_USB_TYPE_CDP;
			break;
		case STANDARD_CHARGER:
		case NONSTANDARD_CHARGER:
			val->intval = POWER_SUPPLY_USB_TYPE_DCP;
			break;
		default:
			val->intval = POWER_SUPPLY_USB_TYPE_UNKNOWN;
		}
		return 0;
	}
	/* Stock USB defaults in uA and uV, independent of negotiation. */
	if (psy->desc == &mt->usb_desc) {
		if (prop == POWER_SUPPLY_PROP_CURRENT_MAX) {
			val->intval = 500000;
			return 0;
		}
		if (prop == POWER_SUPPLY_PROP_VOLTAGE_MAX) {
			val->intval = 5000000;
			return 0;
		}
	}
	if (prop != POWER_SUPPLY_PROP_ONLINE)
		return -EINVAL;
	if (state == JD_NO_SAMPLE)
		return -ENODATA;
	if (psy->desc == &mt->chg_desc)
		val->intval = state == STANDARD_HOST ||
			      state == CHARGING_HOST ||
			      state == NONSTANDARD_CHARGER ||
			      state == STANDARD_CHARGER;
	else if (state == JD_SOURCE_ERROR || state == CHARGER_UNKNOWN)
		return -ENODATA;
	else if (psy->desc == &mt->ac_desc)
		val->intval = state == STANDARD_CHARGER ||
			      state == NONSTANDARD_CHARGER;
	else
		val->intval = state == STANDARD_HOST || state == CHARGING_HOST;
	return 0;
}

static int jd_register_supplies(struct platform_device *pdev,
				struct mt_charger *mt)
{
	struct device *dev = &pdev->dev;
	struct {
		struct power_supply_desc *desc;
		struct power_supply **out;
		const char *name;
		enum power_supply_type type;
		enum power_supply_property *props;
		unsigned int count;
	} entries[] = {
		{ &mt->chg_desc, &mt->chg_psy, "charger", POWER_SUPPLY_TYPE_UNKNOWN,
		  jd_online, ARRAY_SIZE(jd_online) },
		{ &mt->ac_desc, &mt->ac_psy, "ac", POWER_SUPPLY_TYPE_MAINS,
		  jd_online, ARRAY_SIZE(jd_online) },
		{ &mt->main_desc, &mt->main_psy, "main", POWER_SUPPLY_TYPE_UNKNOWN,
		  jd_present, ARRAY_SIZE(jd_present) },
		{ &mt->usb_desc, &mt->usb_psy, "usb", POWER_SUPPLY_TYPE_USB,
		  jd_usb_props, ARRAY_SIZE(jd_usb_props) },
	};
	struct power_supply_config cfg = { .drv_data = mt };
	unsigned int i;
	int ret;

	mt->usb_desc.usb_types = jd_usb_types;
	mt->usb_desc.num_usb_types = ARRAY_SIZE(jd_usb_types);
	for (i = 0; i < ARRAY_SIZE(entries); i++) {
		struct power_supply_desc *desc = entries[i].desc;
		struct power_supply *psy;

		desc->name = entries[i].name;
		desc->type = entries[i].type;
		desc->properties = entries[i].props;
		desc->num_properties = entries[i].count;
		desc->get_property = jd_get_property;
		psy = devm_power_supply_register(dev, desc, &cfg);
		if (IS_ERR(psy))
			return PTR_ERR(psy);
		*entries[i].out = psy;
	}
	ret = device_create_file(dev, &dev_attr_p0_session);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, mt);
	mutex_lock(&jd_supply_lock);
	jd_owner = mt;
	mutex_unlock(&jd_supply_lock);
	jd_p10_charger_kick();
	return 0;
}

static void jd_unregister_supplies(struct platform_device *pdev)
{
	mutex_lock(&jd_supply_lock);
	jd_owner = NULL;
	mutex_unlock(&jd_supply_lock);
	device_remove_file(&pdev->dev, &dev_attr_p0_session);
	/* devres releases the supplies before their embedded descriptors. */
}
#endif

static int mt_charger_probe(struct platform_device *pdev)
{
	int ret = 0;
	struct chg_type_info *cti = NULL;
	struct mt_charger *mt_chg = NULL;
	#ifdef CONFIG_EXTCON_USB_CHG
	struct usb_extcon_info *info;
	#endif
	struct device *dev = NULL;
	struct device_node *boot_node = NULL;
	struct tag_bootmode *tag = NULL;
	int boot_mode = 11;//UNKNOWN_BOOT

	check_cable_in = 0;
	chr_err("%s: check_cable_in: %d\n", __func__, check_cable_in);
	pr_info("%s\n", __func__);

	mt_chg = devm_kzalloc(&pdev->dev, sizeof(*mt_chg), GFP_KERNEL);
	if (!mt_chg)
		return -ENOMEM;

	mt_chg->dev = &pdev->dev;
	mt_chg->chg_online = false;
	mt_chg->chg_type = CHARGER_UNKNOWN;
	mt_chg->chg1_dev = NULL;
#if defined(CONFIG_TCPC_CLASS) && defined(CONFIG_CHARGER_SGM415XX)
	/* Native path requires a real port. Avoid transient supply publication
	 * on each deferred probe. Leave the native notifier lookup intact.
	 */
	{
		struct tcpc_device *port = tcpc_dev_get_by_name("type_c_port0");

		if (!port)
			return -EPROBE_DEFER;
		put_device(&port->dev);
	}
#endif
#ifdef CONFIG_JD_P10_P0_SUPPLIES
	/* K140: publish the diagnostic supply views, then keep the native TCPC
	 * notifier/timeout setup below alive in hybrid builds.
	 */
	ret = jd_register_supplies(pdev, mt_chg);
	if (ret)
		return ret;
#ifndef CONFIG_TCPC_CLASS
	return 0;
#else
	goto jd_after_supplies;
#endif
#endif
#ifdef CONFIG_MTK_REVERSE_CHG_ENABLE
	reverse_pinctrl = devm_pinctrl_get(&pdev->dev);
	if (IS_ERR(reverse_pinctrl)) {
		pr_err("Failed to get reverse_pinctrl.\n");
		ret = PTR_ERR(reverse_pinctrl);
		return ret;
	}

	reverse_enable = pinctrl_lookup_state(
			reverse_pinctrl, "reverse_high");
	if (IS_ERR(reverse_enable)) {
		pr_err("Failed to init reverse_high\n");
		ret = PTR_ERR(reverse_enable);
	}
	reverse_disable = pinctrl_lookup_state(
			reverse_pinctrl, "reverse_low");
	if (IS_ERR(reverse_disable)) {
		pr_err("Failed to init reverse_low\n");
		ret = PTR_ERR(reverse_disable);
	}

	reverse_gpio = of_get_named_gpio(pdev->dev.of_node, "reverse-gpio", 0);
	pr_err("dhx--rever gpio: %d\n", reverse_gpio);
#endif
	mt_chg->chg_desc.name = "charger";
	mt_chg->chg_desc.type = POWER_SUPPLY_TYPE_UNKNOWN;
	mt_chg->chg_desc.properties = mt_charger_properties;
	mt_chg->chg_desc.num_properties = ARRAY_SIZE(mt_charger_properties);
	mt_chg->chg_desc.set_property = mt_charger_set_property;
	mt_chg->chg_desc.get_property = mt_charger_get_property;
	mt_chg->chg_desc.property_is_writeable = mt_chg_is_writeable;
	mt_chg->chg_cfg.drv_data = mt_chg;

	mt_chg->ac_desc.name = "ac";
	mt_chg->ac_desc.type = POWER_SUPPLY_TYPE_MAINS;
	mt_chg->ac_desc.properties = mt_ac_properties;
	mt_chg->ac_desc.num_properties = ARRAY_SIZE(mt_ac_properties);
	mt_chg->ac_desc.get_property = mt_ac_get_property;
	mt_chg->ac_cfg.drv_data = mt_chg;

	mt_chg->usb_desc.name = "usb";
	mt_chg->usb_desc.type = POWER_SUPPLY_TYPE_USB;
	mt_chg->usb_desc.properties = mt_usb_properties;
	mt_chg->usb_desc.num_properties = ARRAY_SIZE(mt_usb_properties);
	mt_chg->usb_desc.get_property = mt_usb_get_property;
	mt_chg->usb_desc.set_property = mt_usb_set_property;
	mt_chg->usb_desc.property_is_writeable = mt_usb_is_writeable;
	mt_chg->usb_cfg.drv_data = mt_chg;

	mt_chg->main_desc.name = "main";
	mt_chg->main_desc.type = POWER_SUPPLY_TYPE_MAINS;
	mt_chg->main_desc.properties = mt_main_properties;
	mt_chg->main_desc.num_properties = ARRAY_SIZE(mt_main_properties);
	mt_chg->main_desc.get_property = mt_main_get_property;
	mt_chg->main_desc.set_property = mt_main_set_property;
	mt_chg->main_desc.property_is_writeable = mt_main_is_writeable;
	mt_chg->main_cfg.drv_data = mt_chg;

	mt_chg->chg_psy = power_supply_register(&pdev->dev,
		&mt_chg->chg_desc, &mt_chg->chg_cfg);
	if (IS_ERR(mt_chg->chg_psy)) {
		dev_notice(&pdev->dev, "Failed to register power supply: %ld\n",
			PTR_ERR(mt_chg->chg_psy));
		ret = PTR_ERR(mt_chg->chg_psy);
		return ret;
	}

	mt_chg->ac_psy = power_supply_register(&pdev->dev, &mt_chg->ac_desc,
		&mt_chg->ac_cfg);
	if (IS_ERR(mt_chg->ac_psy)) {
		dev_notice(&pdev->dev, "Failed to register power supply: %ld\n",
			PTR_ERR(mt_chg->ac_psy));
		ret = PTR_ERR(mt_chg->ac_psy);
		goto err_ac_psy;
	}

	mt_chg->main_psy = power_supply_register(&pdev->dev, &mt_chg->main_desc,
		&mt_chg->main_cfg);
	if (IS_ERR(mt_chg->main_psy)) {
		dev_notice(&pdev->dev, "Failed to register power supply: %ld\n",
			PTR_ERR(mt_chg->main_psy));
		ret = PTR_ERR(mt_chg->main_psy);
		goto err_main_psy;
	}

	mt_chg->usb_psy = power_supply_register(&pdev->dev, &mt_chg->usb_desc,
		&mt_chg->usb_cfg);
	if (IS_ERR(mt_chg->usb_psy)) {
		dev_notice(&pdev->dev, "Failed to register power supply: %ld\n",
			PTR_ERR(mt_chg->usb_psy));
		ret = PTR_ERR(mt_chg->usb_psy);
		goto err_usb_psy;
	}

#if defined(CONFIG_JD_P10_P0_SUPPLIES) && defined(CONFIG_TCPC_CLASS)
jd_after_supplies:
#endif
	cti = devm_kzalloc(&pdev->dev, sizeof(*cti), GFP_KERNEL);
	if (!cti) {
		ret = -ENOMEM;
		goto err_no_mem;
	}
	cti->dev = &pdev->dev;

#ifdef CONFIG_TCPC_CLASS
	cti->tcpc_dev = tcpc_dev_get_by_name("type_c_port0");
	if (cti->tcpc_dev == NULL) {
		pr_info("%s: tcpc device not ready, defer\n", __func__);
		ret = -EPROBE_DEFER;
		goto err_get_tcpc_dev;
	}
#endif

	/* K277: the dummy charger_consumer lived in the global consumer_head
	 * list forever (and on probe failure/remove leaked with a dangling
	 * dev pointer). enable_chg_type_det() resolves primary_chg itself, so
	 * no consumer object is needed here.
	 */
	dev = &(pdev->dev);
	if (dev != NULL) {
		boot_node = of_parse_phandle(dev->of_node, "bootmode", 0);
		if (!boot_node) {
			chr_err("%s: failed to get boot mode phandle\n", __func__);
		} else {
			tag = (struct tag_bootmode *)of_get_property(boot_node, "atag,boot", NULL);
			if (!tag)
				chr_err("%s: failed to get atag,boot\n", __func__);
			else
				boot_mode = tag->bootmode;
			of_node_put(boot_node);
		}
	}
	//ret = get_boot_mode();
	if (boot_mode == KERNEL_POWER_OFF_CHARGING_BOOT ||
	    boot_mode == LOW_POWER_OFF_CHARGING_BOOT)
		cti->tcpc_kpoc = true;
	pr_info("%s KPOC(%d)\n", __func__, cti->tcpc_kpoc);

	/* Init Charger Detection */
	mutex_init(&cti->chgdet_lock);
	atomic_set(&cti->chgdet_cnt, 0);

	init_waitqueue_head(&cti->waitq);

	/* Init power off work */
	cti->pwr_off_wq = create_singlethread_workqueue("tcpc_power_off");
	if (!cti->pwr_off_wq) {
		ret = -ENOMEM;
		goto err_get_tcpc_dev;
	}
	INIT_WORK(&cti->pwr_off_work, tcpc_power_off_work_handler);

	cti->chg_in_wq = create_singlethread_workqueue("charger_in");
	if (!cti->chg_in_wq) {
		ret = -ENOMEM;
		goto err_get_tcpc_dev;
	}
	INIT_WORK(&cti->chg_in_work, charger_in_work_handler);

	mt_chg->cti = cti;
	platform_set_drvdata(pdev, mt_chg);
	device_init_wakeup(&pdev->dev, true);

	cti->chgdet_task = kthread_run(
				chgdet_task_threadfn, cti, "chgdet_thread");
	ret = PTR_ERR_OR_ZERO(cti->chgdet_task);
	if (ret < 0) {
		pr_info("%s: create chg det work fail\n", __func__);
		cti->chgdet_task = NULL;
		goto err_get_tcpc_dev;
	}

#ifdef CONFIG_TCPC_CLASS
	cti->pd_nb.notifier_call = pd_tcp_notifier_call;
	ret = register_tcp_dev_notifier(cti->tcpc_dev,
		&cti->pd_nb, TCP_NOTIFY_TYPE_ALL);
	if (ret < 0) {
		pr_info("%s: register tcpc notifer fail\n", __func__);
		cti->pd_nb.notifier_call = NULL;
		ret = -EINVAL;
		goto err_get_tcpc_dev;
	}
#endif

#ifdef CONFIG_MACH_MT6771
	cti->psy_nb.notifier_call = mt6370_psy_notifier;
	ret = power_supply_reg_notifier(&cti->psy_nb);
	if (ret)
		pr_info("fail to register notifer\n");

	cti->chr_psy = power_supply_get_by_name("mt6370_pmu_charger");
	if (IS_ERR_OR_NULL(cti->chr_psy))
		pr_info("%s, fail to get chr_psy\n", __func__);
#endif

	#ifdef CONFIG_EXTCON_USB_CHG
	info = devm_kzalloc(mt_chg->dev, sizeof(*info), GFP_KERNEL);
	if (!info) {
		ret = -ENOMEM;
		goto err_get_tcpc_dev;
	}

	info->dev = mt_chg->dev;
	mt_chg->extcon_info = info;

	INIT_DELAYED_WORK(&mt_chg->extcon_work, init_extcon_work);
	schedule_delayed_work(&mt_chg->extcon_work, 0);
	#endif

	pr_info("%s done\n", __func__);
	return 0;

err_get_tcpc_dev:
	if (cti->tcpc_dev && cti->pd_nb.notifier_call)
		unregister_tcp_dev_notifier(cti->tcpc_dev,
			&cti->pd_nb, TCP_NOTIFY_TYPE_ALL);
	if (cti->chgdet_task) {
		kthread_stop(cti->chgdet_task);
		cti->chgdet_task = NULL;
	}
	if (cti->chg_in_wq) {
		destroy_workqueue(cti->chg_in_wq);
		cti->chg_in_wq = NULL;
	}
	if (cti->pwr_off_wq) {
		destroy_workqueue(cti->pwr_off_wq);
		cti->pwr_off_wq = NULL;
	}
	if (cti->tcpc_dev) {
		put_device(&cti->tcpc_dev->dev);
		cti->tcpc_dev = NULL;
	}
	device_init_wakeup(&pdev->dev, false);
	mt_chg->cti = NULL;
	platform_set_drvdata(pdev, NULL);
	devm_kfree(&pdev->dev, cti);
err_no_mem:
#ifdef CONFIG_JD_P10_P0_SUPPLIES
	jd_unregister_supplies(pdev);
#endif
#ifndef CONFIG_JD_P10_P0_SUPPLIES
	power_supply_unregister(mt_chg->usb_psy);
#endif
err_usb_psy:
#ifndef CONFIG_JD_P10_P0_SUPPLIES
	power_supply_unregister(mt_chg->main_psy);
#endif
err_main_psy:
#ifndef CONFIG_JD_P10_P0_SUPPLIES
	power_supply_unregister(mt_chg->ac_psy);
#endif
err_ac_psy:
#ifndef CONFIG_JD_P10_P0_SUPPLIES
	power_supply_unregister(mt_chg->chg_psy);
#endif
	return ret;
}

static int mt_charger_remove(struct platform_device *pdev)
{
	struct mt_charger *mt_charger = platform_get_drvdata(pdev);
	struct chg_type_info *cti;

	if (!mt_charger)
		return 0;
	cti = mt_charger->cti;

	pr_info("%s\n", __func__);
	if (cti) {
		if (cti->tcpc_dev) {
			if (cti->pd_nb.notifier_call)
				unregister_tcp_dev_notifier(cti->tcpc_dev,
					&cti->pd_nb, TCP_NOTIFY_TYPE_ALL);
			put_device(&cti->tcpc_dev->dev);
			cti->tcpc_dev = NULL;
		}
		if (cti->chgdet_task) {
			kthread_stop(cti->chgdet_task);
			cti->chgdet_task = NULL;
		}
		if (cti->chg_in_wq) {
			destroy_workqueue(cti->chg_in_wq);
			cti->chg_in_wq = NULL;
		}
		if (cti->pwr_off_wq) {
			destroy_workqueue(cti->pwr_off_wq);
			cti->pwr_off_wq = NULL;
		}
		mt_charger->cti = NULL;
	}
	device_init_wakeup(&pdev->dev, false);
#ifdef CONFIG_JD_P10_P0_SUPPLIES
	jd_unregister_supplies(pdev);
#else
	power_supply_unregister(mt_charger->chg_psy);
	power_supply_unregister(mt_charger->ac_psy);
	power_supply_unregister(mt_charger->usb_psy);
	power_supply_unregister(mt_charger->main_psy);
#endif

	platform_set_drvdata(pdev, NULL);
	return 0;
}

#ifdef CONFIG_PM_SLEEP
static int mt_charger_suspend(struct device *dev)
{
	/* struct mt_charger *mt_charger = dev_get_drvdata(dev); */
	return 0;
}

static int mt_charger_resume(struct device *dev)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct mt_charger *mt_charger = platform_get_drvdata(pdev);

	power_supply_changed(mt_charger->chg_psy);
	power_supply_changed(mt_charger->ac_psy);
	power_supply_changed(mt_charger->usb_psy);
	power_supply_changed(mt_charger->main_psy);
	return 0;
}
#endif

static SIMPLE_DEV_PM_OPS(mt_charger_pm_ops, mt_charger_suspend,
	mt_charger_resume);

static const struct of_device_id mt_charger_match[] = {
	{ .compatible = "mediatek,mt-charger", },
	{ },
};
static struct platform_driver mt_charger_driver = {
	.probe = mt_charger_probe,
	.remove = mt_charger_remove,
	.driver = {
		.name = "mt-charger-det",
		.owner = THIS_MODULE,
		.pm = &mt_charger_pm_ops,
		.of_match_table = mt_charger_match,
	},
};

/* Legacy api to prevent build error */
bool upmu_is_chr_det(void)
{
#if defined(CONFIG_JD_P10_USB_CHRDET) || \
	(defined(CONFIG_TCPC_HUSB311) && defined(CONFIG_EXTCON_MTK_USB) && \
	 defined(CONFIG_CHARGER_SGM415XX))
	/* No active PMIC publisher. Keep bus I/O off the caller's path. */
	return jd_p10_cable_present();
#else
	struct mt_charger *mtk_chg;
	struct power_supply *psy = power_supply_get_by_name("charger");

	if (!psy) {
		pr_info("%s: get power supply failed\n", __func__);
		return -EINVAL;
	}
	mtk_chg = power_supply_get_drvdata(psy);
	return mtk_chg->chg_online;
#endif
}

/* Legacy api to prevent build error */
bool pmic_chrdet_status(void)
{
	if (upmu_is_chr_det())
		return true;

	pr_notice("%s: No charger\n", __func__);
	return false;
}

enum charger_type mt_get_charger_type(void)
{
#if defined(CONFIG_JD_P10_USB_CHRDET) && defined(CONFIG_CHARGER_SGM415XX)
	extern int hw_charging_get_charger_type(void);

	/* SGM4154x is the active charger class; mt-charger defers without TCPC. */
	return (enum charger_type)hw_charging_get_charger_type();
#else
	struct mt_charger *mtk_chg;
	struct power_supply *psy = power_supply_get_by_name("charger");

	if (!psy) {
		pr_info("%s: get power supply failed\n", __func__);
		return -EINVAL;
	}
	mtk_chg = power_supply_get_drvdata(psy);
	return mtk_chg->chg_type;
#endif
}

bool mt_charger_plugin(void)
{
#if defined(CONFIG_JD_P10_USB_CHRDET)
	/* Cable presence is owned by the CHRDET polling role. */
	return jd_p10_cable_present();
#else
	struct mt_charger *mtk_chg;
	struct power_supply *psy = power_supply_get_by_name("charger");
	struct chg_type_info *cti;

	if (!psy) {
		pr_info("%s: get power supply failed\n", __func__);
		return -EINVAL;
	}
	mtk_chg = power_supply_get_drvdata(psy);
	cti = mtk_chg->cti;
	pr_info("%s plugin:%d\n", __func__, cti->plugin);

	return cti->plugin;
#endif
}

static s32 __init mt_charger_det_init(void)
{
	return platform_driver_register(&mt_charger_driver);
}

static void __exit mt_charger_det_exit(void)
{
	platform_driver_unregister(&mt_charger_driver);
}

device_initcall(mt_charger_det_init);
module_exit(mt_charger_det_exit);

MODULE_DESCRIPTION("mt-charger-detection");
MODULE_AUTHOR("MediaTek");
MODULE_LICENSE("GPL v2");

#endif /* CONFIG_MTK_FPGA */
