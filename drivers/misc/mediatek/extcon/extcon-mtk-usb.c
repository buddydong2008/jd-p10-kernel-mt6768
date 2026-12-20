// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2020 MediaTek Inc.
 */

#include <linux/extcon-provider.h>
#include <linux/gpio/consumer.h>
#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/jiffies.h>
#include <linux/atomic.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/usb/role.h>
#include <linux/workqueue.h>

#include "extcon-mtk-usb.h"

#ifdef CONFIG_JD_P10_USB_CHRDET
#include <mt-plat/upmu_common.h>
#endif

#if defined(CONFIG_JD_P10_USB_CHRDET) || defined(CONFIG_TCPC_HUSB311)
#include <linux/jd_p10_cable.h>

/* One built-in board port. No reader needs an extcon lifetime reference. */
static bool jd_cable_present;

bool jd_p10_cable_present(void)
{
	return READ_ONCE(jd_cable_present);
}
#endif

#ifdef CONFIG_TCPC_CLASS
#include "tcpm.h"
#endif
#ifdef CONFIG_TCPC_HUSB311
#include "tcpci_core.h"
#endif

#ifdef CONFIG_MTK_USB_TYPEC_U3_MUX
#include "../typec/switch/mux_switch.h"
#endif

static struct mtk_extcon_info *g_extcon;

static const unsigned int usb_extcon_cable[] = {
	EXTCON_USB,
	EXTCON_USB_HOST,
	EXTCON_NONE,
};

static void mtk_usb_extcon_update_role(struct work_struct *work)
{
	struct usb_role_info *role = container_of(to_delayed_work(work),
					struct usb_role_info, dwork);
	struct mtk_extcon_info *extcon = role->extcon;
	unsigned int cur_dr, new_dr;

	cur_dr = extcon->c_role;
	new_dr = role->d_role;

	dev_info(extcon->dev, "cur_dr(%d) new_dr(%d)\n", cur_dr, new_dr);

	/* none -> device */
	if (cur_dr == DUAL_PROP_DR_NONE &&
			new_dr == DUAL_PROP_DR_DEVICE) {
		extcon_set_state_sync(extcon->edev, EXTCON_USB, true);
	/* none -> host */
	} else if (cur_dr == DUAL_PROP_DR_NONE &&
			new_dr == DUAL_PROP_DR_HOST) {
		extcon_set_state_sync(extcon->edev, EXTCON_USB_HOST, true);
	/* device -> none */
	} else if (cur_dr == DUAL_PROP_DR_DEVICE &&
			new_dr == DUAL_PROP_DR_NONE) {
		extcon_set_state_sync(extcon->edev, EXTCON_USB, false);
	/* host -> none */
	} else if (cur_dr == DUAL_PROP_DR_HOST &&
			new_dr == DUAL_PROP_DR_NONE) {
		extcon_set_state_sync(extcon->edev, EXTCON_USB_HOST, false);
	/* device -> host */
	} else if (cur_dr == DUAL_PROP_DR_DEVICE &&
			new_dr == DUAL_PROP_DR_HOST) {
		extcon_set_state_sync(extcon->edev, EXTCON_USB, false);
		extcon_set_state_sync(extcon->edev, EXTCON_USB_HOST, true);
	/* host -> device */
	} else if (cur_dr == DUAL_PROP_DR_HOST &&
			new_dr == DUAL_PROP_DR_DEVICE) {
		extcon_set_state_sync(extcon->edev, EXTCON_USB_HOST, false);
		extcon_set_state_sync(extcon->edev, EXTCON_USB, true);
	}

	/* usb role switch */
	if (extcon->role_sw) {
		if (new_dr == DUAL_PROP_DR_DEVICE)
			usb_role_switch_set_role(extcon->role_sw,
						USB_ROLE_DEVICE);
		else if (new_dr == DUAL_PROP_DR_HOST)
			usb_role_switch_set_role(extcon->role_sw,
						USB_ROLE_HOST);
		else
			usb_role_switch_set_role(extcon->role_sw,
						USB_ROLE_NONE);
	}

	extcon->c_role = new_dr;
	kfree(role);
}

static int mtk_usb_extcon_set_role(struct mtk_extcon_info *extcon,
						unsigned int role)
{
	struct usb_role_info *role_info;

	/* create and prepare worker */
	role_info = kzalloc(sizeof(*role_info), GFP_KERNEL);
	if (!role_info)
		return -ENOMEM;

	INIT_DELAYED_WORK(&role_info->dwork, mtk_usb_extcon_update_role);

	role_info->extcon = extcon;
	role_info->d_role = role;
	/* issue connection work */
	queue_delayed_work(extcon->extcon_wq, &role_info->dwork, 0);

	return 0;
}

#if !defined(CONFIG_USB_MTK_HDRC)
void mt_usb_connect(void)
{
	/* if (g_extcon)
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_DEVICE); */
}
EXPORT_SYMBOL(mt_usb_connect);

void mt_usb_disconnect(void)
{
	/* if (g_extcon)
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_NONE); */
}
EXPORT_SYMBOL(mt_usb_disconnect);
#endif

static int mtk_usb_extcon_psy_notifier(struct notifier_block *nb,
				unsigned long event, void *data)
{
	struct power_supply *psy = data;
	struct mtk_extcon_info *extcon = container_of(nb,
					struct mtk_extcon_info, psy_nb);
	union power_supply_propval pval;
	union power_supply_propval ival;
	union power_supply_propval tval;
	int ret;

	if (event != PSY_EVENT_PROP_CHANGED || psy != extcon->usb_psy)
		return NOTIFY_DONE;

	ret = power_supply_get_property(psy,
				POWER_SUPPLY_PROP_ONLINE, &pval);
	if (ret < 0) {
		dev_info(extcon->dev, "failed to get online prop\n");
		return NOTIFY_DONE;
	}

	ret = power_supply_get_property(psy,
				POWER_SUPPLY_PROP_AUTHENTIC, &ival);
	if (ret < 0) {
		dev_info(extcon->dev, "failed to get authentic prop\n");
		ival.intval = 0;
	}

	ret = power_supply_get_property(psy,
				POWER_SUPPLY_PROP_TYPE, &tval);
	if (ret < 0) {
		dev_info(extcon->dev, "failed to get usb type\n");
		return NOTIFY_DONE;
	}

	dev_info(extcon->dev, "online=%d, ignore_usb=%d, type=%d\n",
				pval.intval, ival.intval, tval.intval);

	if (ival.intval)
		return NOTIFY_DONE;

#ifdef CONFIG_TCPC_CLASS
	if (extcon->c_role == DUAL_PROP_DR_NONE && pval.intval &&
			(tval.intval == POWER_SUPPLY_TYPE_USB ||
			tval.intval == POWER_SUPPLY_TYPE_USB_CDP))
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_DEVICE);
#else
	if (pval.intval && (tval.intval == POWER_SUPPLY_TYPE_USB ||
			tval.intval == POWER_SUPPLY_TYPE_USB_CDP))
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_DEVICE);
	else
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_NONE);
#endif
	return NOTIFY_DONE;
}

static int mtk_usb_extcon_psy_init(struct mtk_extcon_info *extcon)
{
	int ret = 0;
	struct device *dev = extcon->dev;
	union power_supply_propval pval;
	union power_supply_propval ival;
	union power_supply_propval tval;

	extcon->usb_psy = devm_power_supply_get_by_phandle(dev, "charger");
	if (IS_ERR_OR_NULL(extcon->usb_psy)) {
		dev_err(dev, "fail to get usb_psy\n");
		extcon->usb_psy = NULL;
		return -EINVAL;
	}

	extcon->psy_nb.notifier_call = mtk_usb_extcon_psy_notifier;
	ret = power_supply_reg_notifier(&extcon->psy_nb);
	if (ret) {
		dev_err(dev, "fail to register notifer\n");
		return ret;
	}

	ret = power_supply_get_property(extcon->usb_psy,
				POWER_SUPPLY_PROP_ONLINE, &pval);
	if (ret < 0) {
		dev_info(extcon->dev, "failed to get online prop\n");
		return 0;
	}

	ret = power_supply_get_property(extcon->usb_psy,
				POWER_SUPPLY_PROP_AUTHENTIC, &ival);
	if (ret < 0) {
		dev_info(extcon->dev, "failed to get authentic prop\n");
		ival.intval = 0;
	}

	ret = power_supply_get_property(extcon->usb_psy,
				POWER_SUPPLY_PROP_USB_TYPE, &tval);
	if (ret < 0) {
		dev_info(extcon->dev, "failed to get usb type\n");
		return 0;
	}

	dev_info(extcon->dev, "online=%d, ignore_usb=%d, type=%d\n",
				pval.intval, ival.intval, tval.intval);

	if (ival.intval)
		return 0;

	if (pval.intval && (tval.intval == POWER_SUPPLY_USB_TYPE_SDP ||
			tval.intval == POWER_SUPPLY_USB_TYPE_CDP))
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_DEVICE);

	return 0;
}

#if defined ADAPT_CHARGER_V1
#include <mt-plat/v1/charger_class.h>
/*
 * K259: get_charger_by_name() returns a device reference. Do not cache it:
 * after the primary charger unbinds/rebinds a cached pointer is stale and
 * its reference is leaked. Resolve on each transition and put on every exit.
 */
static int mtk_usb_extcon_set_vbus_v1(bool is_on)
{
	struct charger_device *primary_charger;
	int ret = 0, ret2;

	primary_charger = get_charger_by_name("primary_chg");
	if (!primary_charger) {
		pr_info("%s: get primary charger device failed\n", __func__);
		return -ENODEV;
	}
	pr_info("%s: is_on=%d\n", __func__, is_on);
	if (is_on) {
		ret = charger_dev_enable_otg(primary_charger, true);
		if (ret) {
			pr_err("%s: enable_otg(on) failed: %d\n", __func__, ret);
			goto out_put;
		}
		ret = charger_dev_set_boost_current_limit(primary_charger,
							1500000);
		if (ret) {
			pr_err("%s: boost 1.5A failed: %d; rolling back OTG\n",
			       __func__, ret);
			ret2 = charger_dev_enable_otg(primary_charger, false);
			if (ret2)
				pr_err("%s: OTG rollback failed: %d\n",
				       __func__, ret2);
			goto out_put;
		}
	} else {
		ret = charger_dev_enable_otg(primary_charger, false);
		if (ret)
			pr_err("%s: enable_otg(off) failed: %d\n", __func__, ret);
	}
out_put:
	put_device(&primary_charger->dev);
	return ret;
}
#endif //ADAPT_CHARGER_V1

/*
 * K209: VBUS has three states. A confirmed ON/OFF lets repeated polls skip
 * the hardware call, while UNKNOWN (boot, or any failed transition) always
 * drives the hardware. A failed call can never leave a stale ON/OFF cache:
 * the state becomes UNKNOWN so the next attempt re-asserts the rail.
 */
static int __mtk_usb_extcon_set_vbus(struct mtk_extcon_info *extcon,
							bool is_on)
{
	int ret, want = is_on ? JD_VBUS_ON : JD_VBUS_OFF;

	if (extcon->vbus_state == want)
		return 0;
#if defined ADAPT_CHARGER_V1
	ret = mtk_usb_extcon_set_vbus_v1(is_on);
	if (ret) {
		extcon->vbus_state = JD_VBUS_UNKNOWN;
		dev_err(extcon->dev, "JD_USB vbus turn %s failed: %d\n",
			is_on ? "on" : "off", ret);
		return ret;
	}
#else
	{
		struct regulator *vbus = extcon->vbus;
		struct device *dev = extcon->dev;

		if (!vbus) {
			extcon->vbus_state = JD_VBUS_UNKNOWN;
			dev_err(dev, "JD_USB vbus regulator missing\n");
			return -ENODEV;
		}

		dev_info(dev, "vbus turn %s\n", is_on ? "on" : "off");

		if (is_on) {
			if (extcon->vbus_vol) {
				ret = regulator_set_voltage(vbus,
						extcon->vbus_vol, extcon->vbus_vol);
				if (ret) {
					extcon->vbus_state = JD_VBUS_UNKNOWN;
					dev_err(dev, "vbus regulator set voltage failed\n");
					return ret;
				}
			}

			if (extcon->vbus_cur) {
				ret = regulator_set_current_limit(vbus,
						extcon->vbus_cur, extcon->vbus_cur);
				if (ret) {
					extcon->vbus_state = JD_VBUS_UNKNOWN;
					dev_err(dev, "vbus regulator set current failed\n");
					return ret;
				}
			}

			ret = regulator_enable(vbus);
			if (ret) {
				extcon->vbus_state = JD_VBUS_UNKNOWN;
				dev_err(dev, "vbus regulator enable failed\n");
				return ret;
			}
		} else {
			ret = regulator_disable(vbus);
			if (ret) {
				extcon->vbus_state = JD_VBUS_UNKNOWN;
				dev_err(dev, "vbus regulator disable failed: %d\n", ret);
				return ret;
			}
		}
	}
#endif //ADAPT_CHARGER_V1
	extcon->vbus_state = want;
	return 0;
}

/* Serialize every VBUS hardware transition. Role switches never take this
 * lock, so an urgent SOURCE_VBUS OFF worker cannot wait behind a blocked
 * usb_role_switch_set_role(). */
static int mtk_usb_extcon_set_vbus(struct mtk_extcon_info *extcon,
							bool is_on)
{
	int ret;

	mutex_lock(&extcon->jd_vbus_lock);
	ret = __mtk_usb_extcon_set_vbus(extcon, is_on);
	mutex_unlock(&extcon->jd_vbus_lock);
	return ret;
}

#ifdef CONFIG_TCPC_CLASS
static int mtk_extcon_tcpc_notifier(struct notifier_block *nb,
		unsigned long event, void *data)
{
	struct tcp_notify *noti = data;
	struct mtk_extcon_info *extcon =
			container_of(nb, struct mtk_extcon_info, tcpc_nb);
	struct device *dev = extcon->dev;
	bool vbus_on;

	switch (event) {
	case TCP_NOTIFY_SOURCE_VBUS:
		dev_info(dev, "source vbus = %dmv\n",
				 noti->vbus_state.mv);
		vbus_on = (noti->vbus_state.mv) ? true : false;
		mtk_usb_extcon_set_vbus(extcon, vbus_on);
		break;
	case TCP_NOTIFY_TYPEC_STATE:
		dev_info(dev, "old_state=%d, new_state=%d\n",
				noti->typec_state.old_state,
				noti->typec_state.new_state);

#ifdef CONFIG_MTK_USB_TYPEC_U3_MUX
		if ((noti->typec_state.new_state == TYPEC_ATTACHED_SNK ||
			noti->typec_state.new_state == TYPEC_ATTACHED_NORP_SRC ||
			noti->typec_state.new_state == TYPEC_ATTACHED_CUSTOM_SRC)) {
			if (noti->typec_state.polarity == 0)
				usb3_switch_set(TYPEC_ORIENTATION_REVERSE);
			else
				usb3_switch_set(TYPEC_ORIENTATION_NORMAL);
		} else if (noti->typec_state.new_state == TYPEC_ATTACHED_SRC) {
			if (g_extcon->support_u3) {
				if (noti->typec_state.polarity == 0)
					usb3_switch_set(TYPEC_ORIENTATION_REVERSE);
				else
					usb3_switch_set(TYPEC_ORIENTATION_NORMAL);
			} else {
				if (noti->typec_state.polarity == 0)
					usb3_switch_set(TYPEC_ORIENTATION_NORMAL);
				else
					usb3_switch_set(TYPEC_ORIENTATION_REVERSE);
			}
		} else if (noti->typec_state.new_state == TYPEC_UNATTACHED) {
			usb3_switch_set(TYPEC_ORIENTATION_NONE);
		}
#endif
		if (noti->typec_state.old_state == TYPEC_UNATTACHED &&
			noti->typec_state.new_state == TYPEC_ATTACHED_SRC) {
			dev_info(dev, "Type-C SRC plug in\n");
			mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_HOST);
		} else if (!(extcon->bypss_typec_sink) &&
			noti->typec_state.old_state == TYPEC_UNATTACHED &&
			(noti->typec_state.new_state == TYPEC_ATTACHED_SNK ||
			noti->typec_state.new_state == TYPEC_ATTACHED_NORP_SRC ||
			noti->typec_state.new_state == TYPEC_ATTACHED_CUSTOM_SRC)) {
			dev_info(dev, "Type-C SINK plug in\n");
			mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_DEVICE);
		} else if ((noti->typec_state.old_state == TYPEC_ATTACHED_SRC ||
			noti->typec_state.old_state == TYPEC_ATTACHED_SNK ||
			noti->typec_state.old_state == TYPEC_ATTACHED_NORP_SRC ||
			noti->typec_state.old_state == TYPEC_ATTACHED_CUSTOM_SRC) &&
			noti->typec_state.new_state == TYPEC_UNATTACHED) {
			dev_info(dev, "Type-C plug out\n");
			mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_NONE);
		}
		break;
	case TCP_NOTIFY_DR_SWAP:
		dev_info(dev, "%s dr_swap, new role=%d\n",
				__func__, noti->swap_state.new_role);
		if (noti->swap_state.new_role == PD_ROLE_UFP &&
				extcon->c_role != DUAL_PROP_DR_DEVICE) {
			dev_info(dev, "switch role to device\n");
			mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_NONE);
			mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_DEVICE);
		} else if (noti->swap_state.new_role == PD_ROLE_DFP &&
				extcon->c_role != DUAL_PROP_DR_HOST) {
			dev_info(dev, "switch role to host\n");
			mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_NONE);
			mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_HOST);
		}
		break;
	}

	return NOTIFY_OK;
}

static int mtk_usb_extcon_tcpc_init(struct mtk_extcon_info *extcon)
{
	struct tcpc_device *tcpc_dev;
	int ret;

	tcpc_dev = tcpc_dev_get_by_name("type_c_port0");

	if (!tcpc_dev) {
		dev_err(extcon->dev, "get tcpc device fail\n");
		return -ENODEV;
	}

	extcon->tcpc_nb.notifier_call = mtk_extcon_tcpc_notifier;
	ret = register_tcp_dev_notifier(tcpc_dev, &extcon->tcpc_nb,
		TCP_NOTIFY_TYPE_USB | TCP_NOTIFY_TYPE_VBUS |
		TCP_NOTIFY_TYPE_MISC);
	if (ret < 0) {
		dev_err(extcon->dev, "register notifer fail\n");
		return -EINVAL;
	}

	extcon->tcpc_dev = tcpc_dev;

	return 0;
}
#endif

static void mtk_usb_extcon_detect_cable(struct work_struct *work)
{
	struct mtk_extcon_info *extcon = container_of(to_delayed_work(work),
						    struct mtk_extcon_info,
						    wq_detcable);
	int id;

	/* check ID and update cable state */
	id = extcon->id_gpiod ?
		gpiod_get_value_cansleep(extcon->id_gpiod) : 1;

	/* at first we clean states which are no longer active */
	if (id) {
		mtk_usb_extcon_set_vbus(extcon, false);
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_NONE);
	} else {
		mtk_usb_extcon_set_vbus(extcon, true);
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_HOST);
	}
}

static irqreturn_t mtk_usb_idpin_handle(int irq, void *dev_id)
{
	struct mtk_extcon_info *extcon = dev_id;

	/* issue detection work */
	queue_delayed_work(system_power_efficient_wq, &extcon->wq_detcable, 0);

	return IRQ_HANDLED;
}

static int mtk_usb_extcon_id_pin_init(struct mtk_extcon_info *extcon)
{
	int ret = 0;
	int id;

	extcon->id_gpiod = devm_gpiod_get(extcon->dev, "id", GPIOD_IN);

	if (!extcon->id_gpiod || IS_ERR(extcon->id_gpiod)) {
		dev_err(extcon->dev, "failed to get id gpio\n");
		extcon->id_gpiod = NULL;
		return -EINVAL;
	}

	extcon->id_irq = gpiod_to_irq(extcon->id_gpiod);
	if (extcon->id_irq < 0) {
		dev_err(extcon->dev, "failed to get ID IRQ\n");
		extcon->id_gpiod = NULL;
		return -EINVAL;
	}

	INIT_DELAYED_WORK(&extcon->wq_detcable, mtk_usb_extcon_detect_cable);

	ret = devm_request_threaded_irq(extcon->dev, extcon->id_irq, NULL,
			mtk_usb_idpin_handle, IRQF_TRIGGER_RISING |
			IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
			dev_name(extcon->dev), extcon);

	if (ret < 0) {
		dev_err(extcon->dev, "failed to request handler for ID IRQ\n");
		extcon->id_gpiod = NULL;
		return ret;
	}
	enable_irq_wake(extcon->id_irq);

	// get id pin value when boot on
	id = extcon->id_gpiod ?	gpiod_get_value_cansleep(extcon->id_gpiod) : 1;
	dev_info(extcon->dev, "id value : %d\n", id);
	if (!id) {
		mtk_usb_extcon_set_vbus(extcon, true);
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_HOST);
	}

	return 0;
}

#if defined ADAPT_PSY_V1
static void issue_connection_work(unsigned int dr)
{
	if (!g_extcon) {
		pr_info("g_extcon = NULL\n");
		return;
	}

	/* issue connection work */
	mtk_usb_extcon_set_role(g_extcon, dr);
}

void mt_usb_connect_v1(void)
{
	pr_info("%s in mtk extcon\n", __func__);

#if (defined CONFIG_TCPC_CLASS) || (defined CONFIG_CHRDET_VBUS_DETECTION)
	/* check current role to avoid power role swap issue */
	if (g_extcon && g_extcon->c_role == DUAL_PROP_DR_NONE)
		issue_connection_work(DUAL_PROP_DR_DEVICE);
#else
	issue_connection_work(DUAL_PROP_DR_DEVICE);
#endif
}
EXPORT_SYMBOL_GPL(mt_usb_connect_v1);

void mt_usb_disconnect_v1(void)
{
	pr_info("%s  in mtk extcon\n", __func__);
#ifdef CONFIG_TCPC_CLASS
	/* disconnect by tcpc notifier */
#else
	issue_connection_work(DUAL_PROP_DR_NONE);
#endif
}
EXPORT_SYMBOL_GPL(mt_usb_disconnect_v1);
#endif //ADAPT_PSY_V1

#ifdef CONFIG_CHRDET_VBUS_DETECTION
	extern bool mtk_mt_pmic_get_vcdt(void);
#endif

#ifdef CONFIG_TCPC_HUSB311
/* TCPC notifier only updates arbitration inputs and wakes work. */
static int jd_p1_event(struct notifier_block *nb, unsigned long event, void *data)
{
	struct mtk_extcon_info *info =
		container_of(nb, struct mtk_extcon_info, tcpc_nb);
	struct tcp_notify *noti = data;

	if (!noti)
		return NOTIFY_OK;
	if (READ_ONCE(info->jd_shutting_down))
		return NOTIFY_OK;
	if (event == TCP_NOTIFY_TYPEC_STATE) {
		/* K217: input edges only advance the generation. Stale failure
		 * latches become non-current; no event may clear a latch that a
		 * newer failing transaction owns.
		 */
		if (noti->typec_state.old_state == TYPEC_UNATTACHED ||
		    noti->typec_state.new_state == TYPEC_UNATTACHED) {
			WRITE_ONCE(info->jd_dr_override, -1);
			WRITE_ONCE(info->jd_source_vbus_req, JD_VBUS_REQ_UNKNOWN);
		}
		if (noti->typec_state.new_state == TYPEC_UNATTACHED)
			WRITE_ONCE(info->jd_power_role, JD_PR_UNKNOWN);
		else if (noti->typec_state.new_state == TYPEC_ATTACHED_SNK)
			WRITE_ONCE(info->jd_power_role, JD_PR_SNK);
		else if (noti->typec_state.new_state == TYPEC_ATTACHED_SRC)
			WRITE_ONCE(info->jd_power_role,
				   noti->typec_state.old_state == TYPEC_UNATTACHED ?
				   JD_PR_SRC :
				   (READ_ONCE(info->jd_power_role) == JD_PR_UNKNOWN ?
				    JD_PR_SRC : READ_ONCE(info->jd_power_role)));
		atomic_inc(&info->jd_arb_gen);
		mod_delayed_work(system_freezable_wq, &info->jd_work, 0);
	} else if (event == TCP_NOTIFY_DR_SWAP) {
		if (noti->swap_state.new_role == PD_ROLE_DFP)
			WRITE_ONCE(info->jd_dr_override, DUAL_PROP_DR_HOST);
		else if (noti->swap_state.new_role == PD_ROLE_UFP)
			WRITE_ONCE(info->jd_dr_override, DUAL_PROP_DR_DEVICE);
		dev_info(info->dev, "JD_USB DR_SWAP new_role=%d override=%d\n",
			 noti->swap_state.new_role,
			 READ_ONCE(info->jd_dr_override));
		atomic_inc(&info->jd_arb_gen);
		mod_delayed_work(system_freezable_wq, &info->jd_work, 0);
	} else if (event == TCP_NOTIFY_PR_SWAP) {
		if (noti->swap_state.new_role == PD_ROLE_SOURCE)
			WRITE_ONCE(info->jd_power_role, JD_PR_SRC);
		else if (noti->swap_state.new_role == PD_ROLE_SINK)
			WRITE_ONCE(info->jd_power_role, JD_PR_SNK);
		WRITE_ONCE(info->jd_source_vbus_req, JD_VBUS_REQ_UNKNOWN);
		dev_info(info->dev, "JD_USB PR_SWAP new_role=%d power_role=%d\n",
			 noti->swap_state.new_role,
			 READ_ONCE(info->jd_power_role));
		atomic_inc(&info->jd_arb_gen);
		mod_delayed_work(system_freezable_wq, &info->jd_work, 0);
	} else if (event == TCP_NOTIFY_SOURCE_VBUS) {
		/* K209: SOURCE_VBUS is a supply request only. mv==0 must not
		 * infer SNK; only TYPEC_STATE/PR_SWAP set jd_power_role.
		 */
		WRITE_ONCE(info->jd_source_vbus_req,
			   noti->vbus_state.mv ? JD_VBUS_REQ_ON :
			   JD_VBUS_REQ_OFF);
		dev_info(info->dev, "JD_USB source vbus req=%dmv power_role=%d\n",
			 noti->vbus_state.mv,
			 READ_ONCE(info->jd_power_role));
		atomic_inc(&info->jd_arb_gen);
		/* OFF must not wait for jd_work (which may be blocked inside a
		 * role switch) nor for the failure latch. */
		if (!noti->vbus_state.mv && info->jd_vbus_wq)
			mod_delayed_work(info->jd_vbus_wq,
					 &info->jd_vbus_stop_work, 0);
		mod_delayed_work(system_freezable_wq, &info->jd_work, 0);
	}
	return NOTIFY_OK;
}

/*
 * K268: The vendor multi-bit notifier API has no partial-failure rollback and
 * its multi-bit unregister stops at the first error.  Register/unregister one
 * category at a time and track exactly which categories remain installed so
 * teardown cannot rely on a boolean that masks residual registrations.
 */
static int jd_p10_tcpc_unbind_mask(struct tcpc_device *tdev,
				   struct mtk_extcon_info *extcon)
{
	static const unsigned int bits[] = {
		TCP_NOTIFY_TYPE_USB,
		TCP_NOTIFY_TYPE_VBUS,
		TCP_NOTIFY_TYPE_MISC,
	};
	int i, err = 0, ret;

	for (i = 0; i < ARRAY_SIZE(bits); i++) {
		unsigned int bit = bits[i];

		if (!(extcon->jd_tcpc_reg_mask & bit))
			continue;
		ret = unregister_tcp_dev_notifier(tdev, &extcon->tcpc_nb, bit);
		if (ret == 0 || ret == -ENOENT) {
			extcon->jd_tcpc_reg_mask &= ~bit;
			continue;
		}
		dev_err(extcon->dev,
			"JD_USB TCPC unbind bit 0x%x failed: %d\n",
			bit, ret);
		if (!err)
			err = ret;
	}
	return err;
}

static int jd_p10_tcpc_bind(struct mtk_extcon_info *extcon,
			    struct tcpc_device *tdev)
{
	static const unsigned int bits[] = {
		TCP_NOTIFY_TYPE_USB,
		TCP_NOTIFY_TYPE_VBUS,
		TCP_NOTIFY_TYPE_MISC,
	};
	int i, ret, rb;

	extcon->tcpc_nb.notifier_call = jd_p1_event;
	for (i = 0; i < ARRAY_SIZE(bits); i++) {
		unsigned int bit = bits[i];

		ret = register_tcp_dev_notifier(tdev, &extcon->tcpc_nb, bit);
		if (ret < 0) {
			dev_warn(extcon->dev,
				 "JD_USB TCPC bind bit 0x%x failed: %d\n",
				 bit, ret);
			rb = jd_p10_tcpc_unbind_mask(tdev, extcon);
			if (rb || extcon->jd_tcpc_reg_mask) {
				dev_err(extcon->dev,
					"JD_USB TCPC bind rollback incomplete mask=0x%x rb=%d; retaining tcpc_dev for teardown\n",
					extcon->jd_tcpc_reg_mask, rb);
				extcon->tcpc_dev = tdev;
				return -EIO;
			}
			return ret;
		}
		extcon->jd_tcpc_reg_mask |= bit;
	}
	extcon->tcpc_dev = tdev;
	return 0;
}

static int jd_p10_tcpc_unbind(struct mtk_extcon_info *extcon)
{
	if (!extcon->jd_tcpc_reg_mask)
		return 0;
	if (!extcon->tcpc_dev) {
		dev_err(extcon->dev,
			"JD_USB TCPC unbind without tcpc_dev mask=0x%x\n",
			extcon->jd_tcpc_reg_mask);
		return -ENODEV;
	}
	return jd_p10_tcpc_unbind_mask(extcon->tcpc_dev, extcon);
}

static int jd_p1_data_port(struct mtk_extcon_info *info, unsigned int *present)
{
	struct power_supply *psy;
	union power_supply_propval type;
	int state, ret;

	state = tcpm_inquire_typec_attach_state(info->tcpc_dev);
	*present = 0;
	if (state != TYPEC_ATTACHED_SNK) {
		WRITE_ONCE(jd_cable_present, false);
		return 0;
	}
	psy = power_supply_get_by_name("sgm4154x-charger");
	if (!psy)
		return -ENODEV;
	/* A sink can have VBUS even when BC1.2 cannot identify its source. */
	ret = power_supply_get_property(psy, POWER_SUPPLY_PROP_PRESENT, &type);
	if (ret) {
		power_supply_put(psy);
		return ret;
	}
	WRITE_ONCE(jd_cable_present, !!type.intval);
	if (!type.intval) {
		power_supply_put(psy);
		return 0;
	}
	ret = power_supply_get_property(psy, POWER_SUPPLY_PROP_USB_TYPE, &type);
	power_supply_put(psy);
	if (ret)
		return ret;
	if (type.intval == POWER_SUPPLY_USB_TYPE_UNKNOWN)
		return -EAGAIN;
	*present = type.intval == POWER_SUPPLY_USB_TYPE_SDP ||
		   type.intval == POWER_SUPPLY_USB_TYPE_CDP;
	return 0;
}
#endif

#if defined(CONFIG_JD_P10_USB_CHRDET) || defined(CONFIG_TCPC_HUSB311)
/* Only promote a stable sample. Do not touch the role between edges. */
#if defined(CONFIG_JD_P10_USB_CHRDET) && defined(CONFIG_CHARGER_SGM415XX)
static int jd_sampled_cable = -EAGAIN;

int jd_p10_cable_state(void)
{
	return READ_ONCE(jd_sampled_cable);
}

static void jd_p10_set_sample(int state)
{
	if (READ_ONCE(jd_sampled_cable) == state)
		return;
	WRITE_ONCE(jd_sampled_cable, state);
	jd_p10_charger_kick();
}
#endif

static irqreturn_t jd_p10_id_irq(int irq, void *dev_id)
{
	struct mtk_extcon_info *extcon = dev_id;

	if (READ_ONCE(extcon->jd_shutting_down))
		return IRQ_HANDLED;
	/* K217: only bump the generation; never clear a failure latch here. */
	atomic_inc(&extcon->jd_arb_gen);
	mod_delayed_work(system_freezable_wq, &extcon->jd_work, 0);
	return IRQ_HANDLED;
}

/* Clear old data-role indication and put the role switch in NONE. */
static int jd_role_enter_none(struct mtk_extcon_info *extcon)
{
	int ret = 0, r;

	if (extcon->c_role == DUAL_PROP_DR_HOST || extcon->c_role == UINT_MAX) {
		r = extcon_set_state_sync(extcon->edev, EXTCON_USB_HOST, false);
		if (r && !ret)
			ret = r;
	}
	if (extcon->c_role == DUAL_PROP_DR_DEVICE || extcon->c_role == UINT_MAX) {
		r = extcon_set_state_sync(extcon->edev, EXTCON_USB, false);
		if (r && !ret)
			ret = r;
	}
	r = usb_role_switch_set_role(extcon->role_sw, USB_ROLE_NONE);
	if (r && !ret)
		ret = r;
	if (ret) {
		extcon->c_role = UINT_MAX;
		extcon->jd_role_unknown = true;
	} else {
		extcon->c_role = DUAL_PROP_DR_NONE;
		extcon->jd_role_unknown = false;
	}
	return ret;
}

/* Publish extcon state only after role switch and VBUS have succeeded. */
static int jd_role_commit_state(struct mtk_extcon_info *extcon,
				unsigned int new_dr)
{
	int ret;

	if (new_dr == DUAL_PROP_DR_NONE) {
		extcon->c_role = DUAL_PROP_DR_NONE;
		extcon->jd_role_unknown = false;
		return 0;
	}
	if (new_dr == DUAL_PROP_DR_HOST) {
		ret = extcon_set_state_sync(extcon->edev, EXTCON_USB, false);
		if (!ret)
			ret = extcon_set_state_sync(extcon->edev, EXTCON_USB_HOST, true);
	} else if (new_dr == DUAL_PROP_DR_DEVICE) {
		ret = extcon_set_state_sync(extcon->edev, EXTCON_USB_HOST, false);
		if (!ret)
			ret = extcon_set_state_sync(extcon->edev, EXTCON_USB, true);
	} else {
		return -EINVAL;
	}
	if (ret) {
		extcon_set_state_sync(extcon->edev, EXTCON_USB, false);
		extcon_set_state_sync(extcon->edev, EXTCON_USB_HOST, false);
		extcon->c_role = UINT_MAX;
		extcon->jd_role_unknown = true;
		return ret;
	}
	extcon->c_role = new_dr;
	extcon->jd_role_unknown = false;
	return 0;
}

/* K217: generation-tagged VBUS failure latch/backoff.
 * A failure is latched only for the arbitration generation that issued the
 * hardware call. Clear is accepted only when the caller's generation is still
 * current, so an old transaction that finishes late can never erase a newer
 * failure latch. All latch fields are protected by jd_vbus_lock.
 */
static bool __jd_vbus_latch_fail_locked(struct mtk_extcon_info *extcon,
					unsigned int gen)
{
	if (gen != atomic_read(&extcon->jd_arb_gen))
		return false;
	WRITE_ONCE(extcon->jd_vbus_fail_gen, gen);
	WRITE_ONCE(extcon->jd_vbus_fail, true);
	if (!extcon->jd_vbus_backoff_ms)
		extcon->jd_vbus_backoff_ms = 250;
	else if (extcon->jd_vbus_backoff_ms < 5000)
		extcon->jd_vbus_backoff_ms =
			min(extcon->jd_vbus_backoff_ms * 2, 5000u);
	extcon->jd_vbus_retry_jiffies = jiffies +
		msecs_to_jiffies(extcon->jd_vbus_backoff_ms);
	return true;
}

static bool __jd_vbus_clear_fail_locked(struct mtk_extcon_info *extcon,
					unsigned int gen)
{
	if (gen != atomic_read(&extcon->jd_arb_gen))
		return false;
	WRITE_ONCE(extcon->jd_vbus_fail, false);
	WRITE_ONCE(extcon->jd_vbus_fail_gen, 0);
	extcon->jd_vbus_backoff_ms = 0;
	extcon->jd_vbus_retry_jiffies = 0;
	return true;
}

static bool jd_vbus_latch_fail(struct mtk_extcon_info *extcon, unsigned int gen)
{
	bool latched;

	mutex_lock(&extcon->jd_vbus_lock);
	latched = __jd_vbus_latch_fail_locked(extcon, gen);
	mutex_unlock(&extcon->jd_vbus_lock);
	return latched;
}

static bool jd_vbus_clear_fail(struct mtk_extcon_info *extcon, unsigned int gen)
{
	bool cleared;

	mutex_lock(&extcon->jd_vbus_lock);
	cleared = __jd_vbus_clear_fail_locked(extcon, gen);
	mutex_unlock(&extcon->jd_vbus_lock);
	return cleared;
}

/* Independent stop path: drives hardware OFF whenever the state is not a
 * confirmed OFF (including UNKNOWN after any failed call). It is never gated
 * on a data-role diff or on the old desired-value cache.
 */
static int jd_vbus_stop(struct mtk_extcon_info *extcon, unsigned int gen)
{
	int ret = mtk_usb_extcon_set_vbus(extcon, false);

	if (ret) {
		jd_vbus_latch_fail(extcon, gen);
		dev_warn_ratelimited(extcon->dev,
			"JD_USB vbus stop failed %d\n", ret);
	}
	return ret;
}

/* Fail-closed: stop VBUS first so a blocking role call cannot delay supply
 * removal, then drop the hardware role indication to NONE. */
static void jd_p10_fail_safe(struct mtk_extcon_info *extcon, const char *why,
			     unsigned int gen)
{
	int r = jd_vbus_stop(extcon, gen);

	if (r)
		dev_warn_ratelimited(extcon->dev,
			"JD_USB fail_safe(%s) vbus off %d backoff=%ums\n",
			why, r, extcon->jd_vbus_backoff_ms);
	r = jd_role_enter_none(extcon);
	if (r)
		dev_warn_ratelimited(extcon->dev,
			"JD_USB fail_safe(%s) role none %d\n", why, r);
}

/* K213: enable VBUS only if the arbitration snapshot is still current.
 * The generation check and the hardware call are atomic under jd_vbus_lock.
 * If an input edge arrives while enabling, undo the enable before returning
 * and let detect re-evaluate the latest inputs. */
static int jd_vbus_try_on(struct mtk_extcon_info *extcon, unsigned int arb_gen)
{
	int ret, stop_ret = 0;
	bool superseded = false;

	mutex_lock(&extcon->jd_vbus_lock);
	if (READ_ONCE(extcon->jd_shutting_down)) {
		mutex_unlock(&extcon->jd_vbus_lock);
		return -EAGAIN;
	}
	if (atomic_read(&extcon->jd_arb_gen) != arb_gen ||
	    READ_ONCE(extcon->jd_source_vbus_req) == JD_VBUS_REQ_OFF) {
		mutex_unlock(&extcon->jd_vbus_lock);
		return -EAGAIN;
	}
	ret = __mtk_usb_extcon_set_vbus(extcon, true);
	if (!ret &&
	    (atomic_read(&extcon->jd_arb_gen) != arb_gen ||
	     READ_ONCE(extcon->jd_source_vbus_req) == JD_VBUS_REQ_OFF)) {
		stop_ret = __mtk_usb_extcon_set_vbus(extcon, false);
		superseded = true;
	}
	mutex_unlock(&extcon->jd_vbus_lock);
	if (superseded)
		return stop_ret ? stop_ret : -EAGAIN;
	return ret;
}

/* Dedicated urgent OFF worker (separate ordered workqueue from jd_work).
 * It ignores the failure latch/backoff, never waits for role switching, and
 * re-arms itself after a failed hardware OFF while the OFF request is still
 * current. A blocking usb_role_switch_set_role() therefore cannot starve the
 * OFF retry path.
 */
static void jd_p10_vbus_stop_work(struct work_struct *work)
{
	struct delayed_work *dwork = to_delayed_work(work);
	struct mtk_extcon_info *extcon =
		container_of(dwork, struct mtk_extcon_info, jd_vbus_stop_work);
	unsigned int gen = 0, retry_ms = 250;
	bool latched = false;
	int ret = 0;

	if (READ_ONCE(extcon->jd_shutting_down))
		return;
	if (READ_ONCE(extcon->jd_source_vbus_req) != JD_VBUS_REQ_OFF)
		goto rearm_detect;

	mutex_lock(&extcon->jd_vbus_lock);
	if (READ_ONCE(extcon->jd_shutting_down)) {
		mutex_unlock(&extcon->jd_vbus_lock);
		return;
	}
	if (READ_ONCE(extcon->jd_source_vbus_req) != JD_VBUS_REQ_OFF) {
		mutex_unlock(&extcon->jd_vbus_lock);
		goto rearm_detect;
	}
	gen = atomic_read(&extcon->jd_arb_gen);
	ret = __mtk_usb_extcon_set_vbus(extcon, false);
	if (ret) {
		latched = __jd_vbus_latch_fail_locked(extcon, gen);
	} else if (atomic_read(&extcon->jd_arb_gen) == gen &&
		   READ_ONCE(extcon->jd_source_vbus_req) == JD_VBUS_REQ_OFF) {
		/* Clear only the latch owned by this still-current request. */
		__jd_vbus_clear_fail_locked(extcon, gen);
	}
	mutex_unlock(&extcon->jd_vbus_lock);

	if (ret) {
		retry_ms = latched && extcon->jd_vbus_backoff_ms ?
			   extcon->jd_vbus_backoff_ms : 250;
		dev_warn_ratelimited(extcon->dev,
			"JD_K217 urgent vbus stop failed %d retry=%ums\n",
			ret, retry_ms);
		if (!READ_ONCE(extcon->jd_shutting_down) &&
		    READ_ONCE(extcon->jd_source_vbus_req) == JD_VBUS_REQ_OFF)
			queue_delayed_work(extcon->jd_vbus_wq,
					   &extcon->jd_vbus_stop_work,
					   msecs_to_jiffies(retry_ms));
	}
rearm_detect:
	/* If a newer request arrived while stopping, make detect re-evaluate;
	 * never leave a confirmed OFF with a pending ON request. */
	if (!READ_ONCE(extcon->jd_shutting_down))
		mod_delayed_work(system_freezable_wq, &extcon->jd_work, 0);
}

static void jd_p10_detect(struct work_struct *work)
{
	struct mtk_extcon_info *extcon =
		container_of(to_delayed_work(work), struct mtk_extcon_info,
			     jd_work);
	unsigned int present = 0, delay_ms = 250, new_dr = DUAL_PROP_DR_NONE;
	bool want_vbus = false;
	bool role_changed, vbus_was_on, vbus_tried = false;
	unsigned int arb_gen;
	enum usb_role role;
	int ret = 0;

	if (READ_ONCE(extcon->jd_shutting_down))
		return;
	arb_gen = atomic_read(&extcon->jd_arb_gen);

#ifdef CONFIG_TCPC_HUSB311
	if (extcon->tcpc_dev) {
		int attach = tcpm_inquire_typec_attach_state(extcon->tcpc_dev);
		int dr_override = READ_ONCE(extcon->jd_dr_override);
		int pr = READ_ONCE(extcon->jd_power_role);
		int req = READ_ONCE(extcon->jd_source_vbus_req);
		int id_rc = 1;
		bool id_host = false, pr_src = false;
		bool want_host = false, want_ufp_src = false;
		bool host_denied = false, id_vbus_default = false;

		if (extcon->id_gpiod)
			id_rc = gpiod_get_value_cansleep(extcon->id_gpiod);
		if (id_rc < 0) {
			dev_warn_ratelimited(extcon->dev,
				"JD_USB id read error %d\n", id_rc);
		} else {
			id_host = (id_rc == 0);
		}

		/* K209 power-role matrix. SNK attached never sources VBUS;
		 * SRC attached defaults to SRC unless PR_SWAP moved us to SNK;
		 * unattached uses legacy grounded-ID OTG; SOURCE_VBUS only
		 * updates req and never changes the power role.
		 */
		if (attach == TYPEC_ATTACHED_SNK) {
			pr_src = false;
		} else if (attach == TYPEC_ATTACHED_SRC) {
			pr_src = (pr != JD_PR_SNK);
		} else if (attach == TYPEC_UNATTACHED) {
			pr_src = id_host;
		} else {
			pr_src = (pr == JD_PR_SRC) ||
				 (id_host && pr != JD_PR_SNK);
		}

		/* K209 data-role matrix. SNK attached forbids HOST (ID/DFP
		 * override ignored); SRC attached defaults HOST and DR_SWAP to
		 * UFP gives DEVICE+SRC with VBUS preserved; UNATTACHED uses
		 * grounded ID for OTG HOST+SRC; HOST requires pr_src.
		 */
		if (attach == TYPEC_ATTACHED_SNK) {
			if (id_host)
				dev_info_ratelimited(extcon->dev,
					"JD_USB id conflict while sink attached: host ignored\n");
			if (dr_override == DUAL_PROP_DR_HOST)
				dev_info_ratelimited(extcon->dev,
					"JD_USB DFP override ignored while sink attached\n");
			want_host = false;
		} else if (attach == TYPEC_ATTACHED_SRC) {
			if (dr_override == DUAL_PROP_DR_DEVICE)
				want_ufp_src = true;
			else
				want_host = true;
		} else if (attach == TYPEC_UNATTACHED) {
			want_host = id_host;
		} else if (dr_override == DUAL_PROP_DR_HOST) {
			want_host = true;
		} else if (dr_override == DUAL_PROP_DR_DEVICE) {
			want_host = false;
		} else {
			want_host = id_host;
		}

		if (want_host && !pr_src) {
			host_denied = true;
			dev_info_ratelimited(extcon->dev,
				"JD_USB HOST denied without SRC (attach=%d pr=%d override=%d)\n",
				attach, pr, dr_override);
			want_host = false;
		}
		if (want_ufp_src && !pr_src)
			want_ufp_src = false;
		/* K213 VBUS request policy: UNKNOWN never enables CC-sourced
		 * VBUS; CC SRC (host or SRC+UFP) requires explicit SOURCE_VBUS ON.
		 * Legacy grounded-ID OTG (non-CC attach) defaults ON unless OFF.
		 */
		id_vbus_default = id_host &&
			attach != TYPEC_ATTACHED_SRC &&
			attach != TYPEC_ATTACHED_SNK;
		if (want_host) {
			WRITE_ONCE(jd_cable_present, false);
			extcon->jd_sample = -1;
			new_dr = DUAL_PROP_DR_HOST;
			want_vbus = (req == JD_VBUS_REQ_ON) ||
				(id_vbus_default && req != JD_VBUS_REQ_OFF);
		} else if (want_ufp_src) {
			/* SRC+UFP (DR_SWAP): DEVICE data role; VBUS requires ON req. */
			WRITE_ONCE(jd_cable_present, false);
			extcon->jd_sample = -1;
			new_dr = DUAL_PROP_DR_DEVICE;
			want_vbus = (req == JD_VBUS_REQ_ON);
		} else {
			/* Sink/device/none path always forbids VBUS. Run the
			 * independent stop path before waiting for a stable sample.
			 */
			want_vbus = false;
			if (extcon->c_role == DUAL_PROP_DR_HOST ||
			    extcon->vbus_state != JD_VBUS_OFF)
				jd_p10_fail_safe(extcon, "matrix-off", arb_gen);
			ret = jd_p1_data_port(extcon, &present);
			/* Hybrid mode: CHRDET fallback until TCPC reports a
			 * data-capable sink. */
			if (ret || !present) {
#if defined(CONFIG_JD_P10_USB_CHRDET)
				unsigned int chrdet = 0;
				int cret = pmic_read_interface(
					PMIC_RGS_CHRDET_ADDR, &chrdet,
					PMIC_RGS_CHRDET_MASK,
					PMIC_RGS_CHRDET_SHIFT);
				if (!cret) {
					present = chrdet;
					ret = 0;
				} else {
					ret = cret;
				}
#endif
			}
			if (ret) {
				extcon->jd_sample = -1;
#if defined(CONFIG_JD_P10_USB_CHRDET) && defined(CONFIG_CHARGER_SGM415XX)
				jd_p10_set_sample(-EIO);
#endif
				if (ret != -EAGAIN)
					dev_warn_ratelimited(extcon->dev,
						"JD_USB sample %d\n", ret);
				jd_p10_fail_safe(extcon, "sample", arb_gen);
				if (READ_ONCE(extcon->jd_vbus_fail) &&
				    READ_ONCE(extcon->jd_vbus_fail_gen) == arb_gen)
					delay_ms = extcon->jd_vbus_backoff_ms;
				goto rearm;
			}
			if (extcon->jd_sample != (int)present) {
				extcon->jd_sample = present;
				delay_ms = 40;
				goto rearm;
			}
#ifdef CONFIG_JD_P10_USB_CHRDET
			WRITE_ONCE(jd_cable_present, !!present);
#ifdef CONFIG_CHARGER_SGM415XX
			jd_p10_set_sample(!!present);
#endif
#endif
			new_dr = present ? DUAL_PROP_DR_DEVICE : DUAL_PROP_DR_NONE;
		}
		if (host_denied || want_ufp_src || want_host)
			dev_info_ratelimited(extcon->dev,
				"JD_USB matrix attach=%d pr=%d req=%d override=%d id_host=%d host=%d ufp_src=%d new_dr=%u\n",
				attach, pr, req, dr_override, id_host,
				want_host, want_ufp_src, new_dr);
		goto apply;
	}
#endif

#if defined(CONFIG_JD_P10_USB_CHRDET)
	ret = pmic_read_interface(PMIC_RGS_CHRDET_ADDR, &present,
				  PMIC_RGS_CHRDET_MASK, PMIC_RGS_CHRDET_SHIFT);
#else
	ret = -ENODEV;
#endif
#ifdef CONFIG_TCPC_HUSB311
	/* Do not register a new notifier once teardown has started. The
	 * race with cleanup is still closed by re-checking the binding
	 * after cleanup has drained jd_work. */
	if (!READ_ONCE(extcon->jd_shutting_down) && !extcon->tcpc_dev) {
		struct tcpc_device *tdev = tcpc_dev_get_by_name("type_c_port0");
		if (tdev) {
			int bind_ret = jd_p10_tcpc_bind(extcon, tdev);

			if (bind_ret == 0) {
				dev_info(extcon->dev, "JD_USB TCPC late bind ok\n");
			} else if (!extcon->tcpc_dev) {
				put_device(&tdev->dev);
			} else {
				dev_warn(extcon->dev,
					 "JD_USB TCPC late bind retained mask=0x%x\n",
					 extcon->jd_tcpc_reg_mask);
			}
		}
	}
#endif
	if (ret) {
		extcon->jd_sample = -1;
#if defined(CONFIG_JD_P10_USB_CHRDET) && defined(CONFIG_CHARGER_SGM415XX)
		jd_p10_set_sample(-EIO);
#endif
		if (ret != -EAGAIN)
			dev_warn_ratelimited(extcon->dev, "JD_USB sample %d\n", ret);
		goto rearm;
	}
	if (extcon->jd_sample != (int)present) {
		extcon->jd_sample = present;
		delay_ms = 40;
		goto rearm;
	}
#ifdef CONFIG_JD_P10_USB_CHRDET
	WRITE_ONCE(jd_cable_present, !!present);
#ifdef CONFIG_CHARGER_SGM415XX
	jd_p10_set_sample(!!present);
#endif
#endif
	new_dr = present ? DUAL_PROP_DR_DEVICE : DUAL_PROP_DR_NONE;

apply:
	if (READ_ONCE(extcon->jd_shutting_down))
		return;
	if (atomic_read(&extcon->jd_arb_gen) != arb_gen) {
		delay_ms = 0;
		goto rearm;
	}

	role_changed = (extcon->c_role != new_dr);
	vbus_was_on = (extcon->vbus_state != JD_VBUS_OFF);

	/* Step 1: independent stop path, BEFORE the latch/backoff gate.
	 * Whenever VBUS is not wanted, drive it OFF regardless of c_role,
	 * cached state or a prior ON/OFF failure latch. */
	if (!want_vbus && extcon->vbus_state != JD_VBUS_OFF) {
		ret = jd_vbus_stop(extcon, arb_gen);
		if (ret) {
			delay_ms = extcon->jd_vbus_backoff_ms ?
				   extcon->jd_vbus_backoff_ms : 250;
			if (extcon->c_role != DUAL_PROP_DR_NONE ||
			    extcon->jd_role_unknown) {
				if (jd_role_enter_none(extcon))
					extcon->jd_role_unknown = true;
			}
			goto rearm;
		}
		jd_vbus_clear_fail(extcon, arb_gen);
	}

	/* Only an ON retry waits for the VBUS failure backoff. OFF requests
	 * were already serviced above and never reach this gate. A latch from
	 * an older arbitration generation never blocks the new snapshot. */
	if (want_vbus && extcon->vbus_state != JD_VBUS_ON &&
	    READ_ONCE(extcon->jd_vbus_fail) &&
	    READ_ONCE(extcon->jd_vbus_fail_gen) == arb_gen &&
	    !time_after_eq(jiffies, extcon->jd_vbus_retry_jiffies)) {
		delay_ms = extcon->jd_vbus_backoff_ms ?
			   extcon->jd_vbus_backoff_ms : 250;
		goto rearm;
	}

	/* Step 2: two-phase role switch. Any failure fails closed. */
	if (role_changed) {
		ret = jd_role_enter_none(extcon);
		if (ret) {
			dev_warn_ratelimited(extcon->dev,
				"JD_USB role none %d\n", ret);
			jd_p10_fail_safe(extcon, "enter-none", arb_gen);
			goto rearm;
		}
		if (new_dr != DUAL_PROP_DR_NONE) {
			role = (new_dr == DUAL_PROP_DR_HOST) ?
			       USB_ROLE_HOST : USB_ROLE_DEVICE;
			ret = usb_role_switch_set_role(extcon->role_sw, role);
			if (ret) {
				extcon->jd_role_unknown = true;
				dev_warn_ratelimited(extcon->dev,
					"JD_USB switch %d\n", ret);
				jd_p10_fail_safe(extcon, "set-role", arb_gen);
				goto rearm;
			}
		}
	}

	/* Step 3: enable VBUS only after the role switch succeeded. On
	 * failure latch + roll back to NONE and force the stop path. */
	if (want_vbus && extcon->vbus_state != JD_VBUS_ON) {
		vbus_tried = true;
		ret = jd_vbus_try_on(extcon, arb_gen);
		if (ret) {
			if (ret == -EAGAIN) {
				if (role_changed) {
					dev_warn_ratelimited(extcon->dev,
						"JD_K231 superseded during role switch; rolling back VBUS/role\n");
					jd_p10_fail_safe(extcon, "role-superseded", arb_gen);
				}
				delay_ms = 0;
				goto rearm;
			}
			jd_vbus_latch_fail(extcon, arb_gen);
			jd_p10_fail_safe(extcon, "vbus-on", arb_gen);
			delay_ms = extcon->jd_vbus_backoff_ms;
			dev_warn_ratelimited(extcon->dev,
				"JD_USB vbus on failed %d backoff=%ums\n",
				ret, extcon->jd_vbus_backoff_ms);
			goto rearm;
		}
	}

	/* Step 4: commit role/extcon state only after VBUS succeeded and the
	 * arbitration snapshot is still current. Check the generation even
	 * when no role change is pending, so a late transaction can never
	 * commit stale state or clear a newer failure latch. */
	if (atomic_read(&extcon->jd_arb_gen) != arb_gen) {
		if (role_changed || vbus_tried) {
			dev_warn_ratelimited(extcon->dev,
				"JD_K231 pre-commit race (role=%d vbus_tried=%d); rolling back VBUS/role\n",
				role_changed, vbus_tried);
			jd_p10_fail_safe(extcon, "precommit-race", arb_gen);
		}
		delay_ms = 0;
		goto rearm;
	}
	if (role_changed) {
		ret = jd_role_commit_state(extcon, new_dr);
		if (ret) {
			dev_warn_ratelimited(extcon->dev,
				"JD_USB extcon %d\n", ret);
			jd_p10_fail_safe(extcon, "commit", arb_gen);
			goto rearm;
		}
		/* K219: jd_role_commit_state() publishes extcon state and may
		 * sleep (extcon_set_state_sync/role switch). A new TCPC or ID edge
		 * can therefore advance jd_arb_gen while this commit is in flight.
		 * The pre-commit check alone cannot close that window. Revalidate
		 * after the commit: if the snapshot is stale, roll the just-
		 * published role back fail-closed (VBUS OFF, then role NONE) so
		 * consumers never retain a stale HOST/DEVICE indication. The edge
		 * already queued jd_work, which will apply the newest snapshot.
		 * Never clear a failure latch owned by the newer generation.
		 */
		if (atomic_read(&extcon->jd_arb_gen) != arb_gen) {
			dev_warn_ratelimited(extcon->dev,
				"JD_K219 commit raced new generation; rolling back\n");
			jd_p10_fail_safe(extcon, "commit-race", arb_gen);
			delay_ms = 0;
			goto rearm;
		}
	}

	/* Fully applied for a still-current snapshot. */
	jd_vbus_clear_fail(extcon, arb_gen);
	if (role_changed ||
	    vbus_was_on != (extcon->vbus_state != JD_VBUS_OFF))
		dev_info(extcon->dev,
			 "JD_USB arb requested=%u vbus_state=%d want_vbus=%d\n",
			 new_dr, extcon->vbus_state, want_vbus);
rearm:
	if (READ_ONCE(extcon->jd_shutting_down))
		return;
	queue_delayed_work(system_freezable_wq, &extcon->jd_work,
			   msecs_to_jiffies(delay_ms));
}
#endif

static int mtk_usb_extcon_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mtk_extcon_info *extcon;
	struct platform_device *conn_pdev;
	struct device_node *conn_np;
	int ret;
#ifdef CONFIG_CHRDET_VBUS_DETECTION
	bool is_vcdt_on;
#endif

	extcon = devm_kzalloc(&pdev->dev, sizeof(*extcon), GFP_KERNEL);
	if (!extcon)
		return -ENOMEM;
	mutex_init(&extcon->jd_vbus_lock);

	extcon->dev = dev;

	/* extcon */
	extcon->edev = devm_extcon_dev_allocate(dev, usb_extcon_cable);
	if (IS_ERR(extcon->edev)) {
		dev_err(dev, "failed to allocate extcon device\n");
		return -ENOMEM;
	}

	ret = devm_extcon_dev_register(dev, extcon->edev);
	if (ret < 0) {
		dev_info(dev, "failed to register extcon device\n");
		return ret;
	}

	/* usb role switch */
	conn_np = of_parse_phandle(dev->of_node, "dev-conn", 0);
	if (!conn_np) {
		dev_info(dev, "failed to get dev-conn node\n");
		return -EINVAL;
	}

	conn_pdev = of_find_device_by_node(conn_np);
	of_node_put(conn_np);
	if (!conn_pdev) {
		dev_info(dev, "failed to get dev-conn pdev\n");
		return -EINVAL;
	}

	extcon->dev_conn.endpoint[0] = kasprintf(GFP_KERNEL,
				"%s-role-switch", dev_name(&conn_pdev->dev));
	put_device(&conn_pdev->dev);
	if (!extcon->dev_conn.endpoint[0])
		return -ENOMEM;
	extcon->dev_conn.endpoint[1] = dev_name(extcon->dev);
	extcon->dev_conn.id = "usb-role-switch";
	device_connection_add(&extcon->dev_conn);

	extcon->role_sw = usb_role_switch_get(extcon->dev);
	if (IS_ERR(extcon->role_sw) ||
	    ((IS_ENABLED(CONFIG_JD_P10_USB_CHRDET) ||
	      IS_ENABLED(CONFIG_TCPC_HUSB311)) && !extcon->role_sw)) {
		dev_err(dev, "failed to get usb role\n");
		device_connection_remove(&extcon->dev_conn);
		kfree(extcon->dev_conn.endpoint[0]);
		return extcon->role_sw ? PTR_ERR(extcon->role_sw) : -EPROBE_DEFER;
	}

#if defined(CONFIG_JD_P10_USB_CHRDET) || defined(CONFIG_TCPC_HUSB311)
	/* Single owner. Never register the generic ID/PSY/host callbacks. */
	extcon->jd_sample = -1;
	extcon->jd_dr_override = -1;
	extcon->jd_power_role = JD_PR_UNKNOWN;
	extcon->jd_source_vbus_req = JD_VBUS_REQ_UNKNOWN;
	extcon->vbus_state = JD_VBUS_UNKNOWN;
	extcon->c_role = UINT_MAX;
	extcon->jd_vbus_fail = false;
	extcon->jd_vbus_fail_gen = 0;
	extcon->jd_vbus_backoff_ms = 0;
	extcon->jd_vbus_retry_jiffies = 0;
	extcon->jd_role_unknown = false;
	extcon->jd_irq_registered = false;
	extcon->jd_irq_wake_enabled = false;
#ifdef CONFIG_TCPC_HUSB311
	extcon->jd_tcpc_reg_mask = 0;
#endif
	extcon->jd_shutting_down = false;
	INIT_DELAYED_WORK(&extcon->jd_work, jd_p10_detect);
	atomic_set(&extcon->jd_arb_gen, 0);
	INIT_DELAYED_WORK(&extcon->jd_vbus_stop_work,
			  jd_p10_vbus_stop_work);
	extcon->jd_vbus_wq = alloc_ordered_workqueue("jd_vbus_stop", 0);
	if (!extcon->jd_vbus_wq) {
		usb_role_switch_put(extcon->role_sw);
		device_connection_remove(&extcon->dev_conn);
		kfree(extcon->dev_conn.endpoint[0]);
		return -ENOMEM;
	}
	extcon->id_gpiod = devm_gpiod_get_optional(dev, "id", GPIOD_IN);
	if (IS_ERR(extcon->id_gpiod)) {
		int gerr = PTR_ERR(extcon->id_gpiod);

		extcon->id_gpiod = NULL;
		if (gerr == -EPROBE_DEFER) {
			destroy_workqueue(extcon->jd_vbus_wq);
			extcon->jd_vbus_wq = NULL;
			usb_role_switch_put(extcon->role_sw);
			device_connection_remove(&extcon->dev_conn);
			kfree(extcon->dev_conn.endpoint[0]);
			return -EPROBE_DEFER;
		}
		dev_warn(dev, "JD_USB id gpio unavailable: %d\n", gerr);
	}
#if !defined(ADAPT_CHARGER_V1)
	dev_warn(dev, "JD_USB built without ADAPT_CHARGER_V1: no vbus regulator acquired\n");
#endif
#ifdef CONFIG_TCPC_HUSB311
	{
		struct tcpc_device *tdev = tcpc_dev_get_by_name("type_c_port0");

		if (tdev) {
			ret = jd_p10_tcpc_bind(extcon, tdev);
			if (ret < 0) {
				if (!extcon->tcpc_dev) {
					put_device(&tdev->dev);
				} else {
					dev_warn(dev,
						 "JD_USB TCPC partial bind retained mask=0x%x\n",
						 extcon->jd_tcpc_reg_mask);
				}
			}
		}
	}
#if defined(CONFIG_JD_P10_USB_CHRDET)
	if (extcon->tcpc_dev)
		dev_info(dev, "JD_USB TCPC sink + MT6358 CHRDET hybrid active\n");
	else
		dev_info(dev, "JD_USB TCPC unavailable; using MT6358 CHRDET fallback\n");
#else
	if (!extcon->tcpc_dev) {
		if (extcon->jd_vbus_wq) {
			destroy_workqueue(extcon->jd_vbus_wq);
			extcon->jd_vbus_wq = NULL;
		}
		usb_role_switch_put(extcon->role_sw);
		device_connection_remove(&extcon->dev_conn);
		kfree(extcon->dev_conn.endpoint[0]);
		return -EPROBE_DEFER;
	}
	dev_info(dev, "JD_USB TCPC sink + SGM data detection active\n");
#endif
#else
	dev_info(dev, "JD_USB MT6358 peripheral detection active\n");
#endif
	if (extcon->id_gpiod) {
		int id_irq = gpiod_to_irq(extcon->id_gpiod);
		int id_val;

		if (id_irq >= 0) {
			extcon->id_irq = id_irq;
			ret = request_threaded_irq(extcon->id_irq, NULL,
					jd_p10_id_irq,
					IRQF_TRIGGER_RISING |
					IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
					dev_name(dev), extcon);
			if (ret < 0) {
				dev_warn(dev, "JD_USB id irq %d request failed: %d\n",
					 extcon->id_irq, ret);
				extcon->id_irq = 0;
			} else {
				extcon->jd_irq_registered = true;
				ret = enable_irq_wake(extcon->id_irq);
				if (ret < 0)
					dev_warn(dev,
						"JD_USB id irq wake failed: %d\n",
						ret);
				else
					extcon->jd_irq_wake_enabled = true;
			}
		} else {
			dev_warn(dev, "JD_USB id gpio has no irq: %d\n", id_irq);
		}
		id_val = gpiod_get_value_cansleep(extcon->id_gpiod);
		if (id_val < 0)
			dev_warn(dev, "JD_USB id read at probe: %d\n", id_val);
		else
			dev_info(dev, "JD_USB id value : %d\n", id_val);
	}
	platform_set_drvdata(pdev, extcon);
	queue_delayed_work(system_freezable_wq, &extcon->jd_work, 0);
	return 0;
#endif

	/* vbus */
	extcon->vbus = devm_regulator_get(dev, "vbus");
	if (IS_ERR(extcon->vbus)) {
		dev_err(dev, "failed to get vbus\n");
		return PTR_ERR(extcon->vbus);
	}

#ifndef CONFIG_CHRDET_VBUS_DETECTION
	if (!of_property_read_u32(dev->of_node, "vbus-voltage",
					&extcon->vbus_vol))
		dev_info(dev, "vbus-voltage=%d", extcon->vbus_vol);

	if (!of_property_read_u32(dev->of_node, "vbus-current",
					&extcon->vbus_cur))
		dev_info(dev, "vbus-current=%d", extcon->vbus_cur);
#endif

	extcon->bypss_typec_sink =
		of_property_read_bool(dev->of_node,
			"mediatek,bypss-typec-sink");

	extcon->extcon_wq = create_singlethread_workqueue("extcon_usb");
	if (!extcon->extcon_wq)
		return -ENOMEM;

	extcon->support_u3 = !of_property_read_bool(dev->of_node, "not_support_u3");
	if (!extcon->support_u3)
		dev_info(dev, "platform does not support U3\n");

	extcon->c_role = DUAL_PROP_DR_DEVICE;

	/* default initial role */
#ifdef CONFIG_CHRDET_VBUS_DETECTION
	is_vcdt_on = mtk_mt_pmic_get_vcdt();
	dev_info(dev, "extcon vcdt %d\n", is_vcdt_on);
	if (is_vcdt_on)
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_DEVICE);
	else
		mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_NONE);
#else
	mtk_usb_extcon_set_role(extcon, DUAL_PROP_DR_NONE);
#endif
	/* default turn off vbus */
	mtk_usb_extcon_set_vbus(extcon, false);

	/*get id resources*/
	ret = mtk_usb_extcon_id_pin_init(extcon);
	if (ret < 0)
		dev_info(dev, "failed to init id pin\n");

	/* power psy */
	ret = mtk_usb_extcon_psy_init(extcon);
	if (ret < 0)
		dev_err(dev, "failed to init psy\n");

#ifdef CONFIG_TCPC_CLASS
	/* tcpc */
	ret = mtk_usb_extcon_tcpc_init(extcon);
	if (ret < 0)
		dev_err(dev, "failed to init tcpc\n");
#endif

	g_extcon = extcon;

	platform_set_drvdata(pdev, extcon);

	return 0;
}

#if defined(CONFIG_JD_P10_USB_CHRDET) || defined(CONFIG_TCPC_HUSB311)
static void jd_p10_cleanup(struct mtk_extcon_info *extcon, bool release_irq)
{
	int ret;

	WRITE_ONCE(extcon->jd_shutting_down, true);
	if (extcon->jd_irq_registered) {
		if (extcon->jd_irq_wake_enabled) {
			ret = disable_irq_wake(extcon->id_irq);
			if (ret)
				dev_warn(extcon->dev,
					"JD_USB disable_irq_wake: %d\n", ret);
			extcon->jd_irq_wake_enabled = false;
		}
		disable_irq(extcon->id_irq);
	}
#ifdef CONFIG_TCPC_HUSB311
	ret = jd_p10_tcpc_unbind(extcon);
	if (ret || extcon->jd_tcpc_reg_mask)
		dev_err(extcon->dev,
			"JD_USB cleanup unbind1 ret=%d mask=0x%x\n",
			ret, extcon->jd_tcpc_reg_mask);
#endif
	/* K213: force a real hardware OFF attempt before waiting on any role
	 * teardown; try_on refuses to enable once jd_shutting_down is set. */
	extcon->vbus_state = JD_VBUS_UNKNOWN;
	ret = mtk_usb_extcon_set_vbus(extcon, false);
	if (ret)
		dev_warn(extcon->dev, "JD_USB cleanup vbus off: %d\n", ret);
#ifdef CONFIG_TCPC_HUSB311
	/* Drain any detect worker (including a late bind already past its
	 * entry guard) before the final unbind.  Once this returns no worker
	 * can install another TCPC notifier. */
	cancel_delayed_work_sync(&extcon->jd_work);
	/* Final unbind after no producer can register again.  Each single-bit
	 * unregister returns only after synchronize_srcu(), so an empty mask
	 * proves every notifier node is removed and no jd_p1_event callback
	 * remains in flight. */
	ret = jd_p10_tcpc_unbind(extcon);
	if (ret || extcon->jd_tcpc_reg_mask)
		dev_err(extcon->dev,
			"JD_USB cleanup unbind2 ret=%d mask=0x%x\n",
			ret, extcon->jd_tcpc_reg_mask);
#endif
	if (extcon->jd_vbus_wq) {
		/* Final unbind has synchronized in-flight notifier callbacks and no
		 * producer can requeue; drain work a racing callback queued before
		 * that synchronize completed, then destroy the workqueue. */
		cancel_delayed_work_sync(&extcon->jd_vbus_stop_work);
		cancel_delayed_work_sync(&extcon->jd_work);
		destroy_workqueue(extcon->jd_vbus_wq);
		extcon->jd_vbus_wq = NULL;
	} else {
		cancel_delayed_work_sync(&extcon->jd_work);
	}
	/* Publish the disconnected state only after jd_work is drained so a
	 * concurrently finishing detect cannot leave stale cable globals. */
#if defined(CONFIG_JD_P10_USB_CHRDET) && defined(CONFIG_CHARGER_SGM415XX)
	WRITE_ONCE(jd_sampled_cable, -EAGAIN);
#endif
	WRITE_ONCE(jd_cable_present, false);
	ret = usb_role_switch_set_role(extcon->role_sw, USB_ROLE_NONE);
	if (ret)
		dev_warn(extcon->dev, "JD_USB cleanup role none: %d\n", ret);
	extcon_set_state_sync(extcon->edev, EXTCON_USB, false);
	extcon_set_state_sync(extcon->edev, EXTCON_USB_HOST, false);
	extcon->c_role = DUAL_PROP_DR_NONE;
	if (release_irq && extcon->jd_irq_registered) {
		free_irq(extcon->id_irq, extcon);
		extcon->jd_irq_registered = false;
	}
}
#endif

static int mtk_usb_extcon_remove(struct platform_device *pdev)
{
	struct mtk_extcon_info *extcon = platform_get_drvdata(pdev);

#if defined(CONFIG_JD_P10_USB_CHRDET) || defined(CONFIG_TCPC_HUSB311)
	jd_p10_cleanup(extcon, true);
	usb_role_switch_put(extcon->role_sw);
#ifdef CONFIG_TCPC_HUSB311
	if (extcon->tcpc_dev)
		put_device(&extcon->tcpc_dev->dev);
#endif
#endif
	if (extcon->dev_conn.id)
		device_connection_remove(&extcon->dev_conn);
	kfree(extcon->dev_conn.endpoint[0]);

	return 0;
}

static void mtk_usb_extcon_shutdown(struct platform_device *pdev)
{
	struct mtk_extcon_info *extcon = platform_get_drvdata(pdev);

#if defined(CONFIG_JD_P10_USB_CHRDET) || defined(CONFIG_TCPC_HUSB311)
	jd_p10_cleanup(extcon, true);
#else
	if (extcon->c_role == DUAL_PROP_DR_HOST) {
		dev_info(extcon->dev, "set host vbus off when shutdown\n");
		mtk_usb_extcon_set_vbus(extcon, false);
	}
#endif
}

static const struct of_device_id mtk_usb_extcon_of_match[] = {
	{ .compatible = "mediatek,extcon-usb", },
	{ },
};
MODULE_DEVICE_TABLE(of, mtk_usb_extcon_of_match);

static struct platform_driver mtk_usb_extcon_driver = {
	.probe		= mtk_usb_extcon_probe,
	.remove		= mtk_usb_extcon_remove,
	.shutdown	= mtk_usb_extcon_shutdown,
	.driver		= {
		.name	= "mtk-extcon-usb",
		.of_match_table = mtk_usb_extcon_of_match,
	},
};

static int __init mtk_usb_extcon_init(void)
{
	return platform_driver_register(&mtk_usb_extcon_driver);
}
late_initcall(mtk_usb_extcon_init);

static void __exit mtk_usb_extcon_exit(void)
{
	platform_driver_unregister(&mtk_usb_extcon_driver);
}
module_exit(mtk_usb_extcon_exit);
