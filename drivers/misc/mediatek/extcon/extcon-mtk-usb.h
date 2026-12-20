/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2020 MediaTek Inc.
 */

enum jd_vbus_state {
	JD_VBUS_UNKNOWN = 0,
	JD_VBUS_OFF,
	JD_VBUS_ON,
};

enum jd_vbus_request {
	JD_VBUS_REQ_UNKNOWN = 0,
	JD_VBUS_REQ_ON,
	JD_VBUS_REQ_OFF,
};

struct mtk_extcon_info {
	struct device *dev;
	struct extcon_dev *edev;
	struct usb_role_switch *role_sw;
	unsigned int c_role; /* current data role */
	struct workqueue_struct *extcon_wq;
	bool support_u3;
	struct regulator *vbus;
	struct gpio_desc *id_gpiod;
	unsigned int vbus_vol;
	unsigned int vbus_cur;
	unsigned int id_irq;
	int vbus_state; /* enum jd_vbus_state; UNKNOWN forces hardware call */
	struct mutex jd_vbus_lock; /* serializes VBUS hardware transitions */
	struct device_connection dev_conn;
	struct power_supply *usb_psy;
	struct notifier_block psy_nb;
	struct delayed_work wq_detcable;
#if defined(CONFIG_JD_P10_USB_CHRDET) || defined(CONFIG_TCPC_HUSB311)
	int jd_sample;
	int jd_dr_override; /* -1: follow CC attach state; else DUAL_PROP_DR_* */
	int jd_power_role; /* enum jd_power_role */
	int jd_source_vbus_req; /* enum jd_vbus_request; never implies PR */
	bool jd_vbus_fail;
	unsigned int jd_vbus_fail_gen; /* generation that owns the latch */
	unsigned int jd_vbus_backoff_ms;
	unsigned long jd_vbus_retry_jiffies;
	bool jd_role_unknown;
	bool jd_irq_registered;
	bool jd_irq_wake_enabled;
	bool jd_shutting_down;
	struct delayed_work jd_work;
	struct workqueue_struct *jd_vbus_wq; /* dedicated urgent OFF worker */
	struct delayed_work jd_vbus_stop_work; /* self-retrying urgent OFF */
	atomic_t jd_arb_gen; /* bumped on every arbitration input change */
#endif
#ifdef CONFIG_TCPC_CLASS
	struct tcpc_device *tcpc_dev;
	struct notifier_block tcpc_nb;
#ifdef CONFIG_TCPC_HUSB311
	unsigned int jd_tcpc_reg_mask; /* K268: installed TCP notify categories */
#endif
#endif
	bool bypss_typec_sink;
};

struct usb_role_info {
	struct mtk_extcon_info *extcon;
	struct delayed_work dwork;
	unsigned int d_role; /* desire data role */
};

enum {
	DUAL_PROP_MODE_UFP = 0,
	DUAL_PROP_MODE_DFP,
	DUAL_PROP_MODE_NONE,
};

enum {
	DUAL_PROP_PR_SRC = 0,
	DUAL_PROP_PR_SNK,
	DUAL_PROP_PR_NONE,
};

enum {
	DUAL_PROP_DR_HOST = 0,
	DUAL_PROP_DR_DEVICE,
	DUAL_PROP_DR_NONE,
};

enum jd_power_role {
	JD_PR_SNK = 0,
	JD_PR_SRC,
	JD_PR_UNKNOWN,
};

#if defined ADAPT_PSY_V1
extern void mt_usb_connect_v1(void);
extern void mt_usb_disconnect_v1(void);
#endif //ADAPT_PSY_V1
