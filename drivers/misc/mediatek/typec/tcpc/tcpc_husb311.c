// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/init.h>
#include <linux/module.h>
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/i2c.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/semaphore.h>
#include <linux/pm_runtime.h>
#include <linux/workqueue.h>
#include <linux/kthread.h>
#include <linux/cpu.h>
#include <linux/version.h>
#include <uapi/linux/sched/types.h>
#include <linux/sched/clock.h>

#include "inc/pd_dbg_info.h"
#include "inc/tcpci.h"
#include "inc/husb311h.h"
#include "inc/husb311-p10.h"

#ifdef CONFIG_RT_REGMAP
#include <mt-plat/rt-regmap.h>
#endif /* CONFIG_RT_REGMAP */

#include <linux/sched/rt.h>

/* #define DEBUG_GPIO	66 */

#define HUSB311H_DRV_VERSION	"JD-P10-sink-test"

#define HUSB311H_IRQ_WAKE_TIME	(500) /* ms */

struct husb311_chip {
	struct i2c_client *client;
	struct device *dev;
#ifdef CONFIG_RT_REGMAP
	struct rt_regmap_device *m_dev;
#endif /* CONFIG_RT_REGMAP */
	struct semaphore io_lock;
	struct semaphore suspend_lock;
	struct tcpc_desc *tcpc_desc;
	struct tcpc_device *tcpc;
	struct kthread_worker irq_worker;
	struct kthread_work irq_work;
	struct task_struct *irq_worker_task;
	struct wakeup_source *irq_wake_lock;

	atomic_t poll_count;
	struct delayed_work	poll_work;

	int irq_gpio;
	int irq;
	int chip_id;
	bool irq_requested;
	bool irq_wake_enabled;
	bool irq_worker_started;
};

#ifdef CONFIG_RT_REGMAP
RT_REG_DECL(TCPC_V10_REG_VID, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_PID, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_DID, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_TYPEC_REV, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_PD_REV, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_PDIF_REV, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_ALERT, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_ALERT_MASK, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_POWER_STATUS_MASK, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_FAULT_STATUS_MASK, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_TCPC_CTRL, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_ROLE_CTRL, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_FAULT_CTRL, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_POWER_CTRL, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_CC_STATUS, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_POWER_STATUS, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_FAULT_STATUS, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_COMMAND, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_MSG_HDR_INFO, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_RX_DETECT, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_RX_BYTE_CNT, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_RX_BUF_FRAME_TYPE, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_RX_HDR, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_RX_DATA, 28, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_TRANSMIT, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_TX_BYTE_CNT, 1, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_TX_HDR, 2, RT_VOLATILE, {});
RT_REG_DECL(TCPC_V10_REG_TX_DATA, 28, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_BMC_CTRL, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_BMCIO_RXDZSEL, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_VCONN_CLIMITEN, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_RT_STATUS, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_RT_INT, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_RT_MASK, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_IDLE_CTRL, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_INTRST_CTRL, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_WATCHDOG_CTRL, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_I2CRST_CTRL, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_SWRESET, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_TTCPC_FILTER, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_DRP_TOGGLE_CYCLE, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_DRP_DUTY_CTRL, 2, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_BMCIO_RXDZEN, 1, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_UNLOCK_PW_2, 2, RT_VOLATILE, {});
RT_REG_DECL(HUSB311H_REG_EFUSE5, 1, RT_VOLATILE, {});

static const rt_register_map_t husb311_chip_regmap[] = {
	RT_REG(TCPC_V10_REG_VID),
	RT_REG(TCPC_V10_REG_PID),
	RT_REG(TCPC_V10_REG_DID),
	RT_REG(TCPC_V10_REG_TYPEC_REV),
	RT_REG(TCPC_V10_REG_PD_REV),
	RT_REG(TCPC_V10_REG_PDIF_REV),
	RT_REG(TCPC_V10_REG_ALERT),
	RT_REG(TCPC_V10_REG_ALERT_MASK),
	RT_REG(TCPC_V10_REG_POWER_STATUS_MASK),
	RT_REG(TCPC_V10_REG_FAULT_STATUS_MASK),
	RT_REG(TCPC_V10_REG_TCPC_CTRL),
	RT_REG(TCPC_V10_REG_ROLE_CTRL),
	RT_REG(TCPC_V10_REG_FAULT_CTRL),
	RT_REG(TCPC_V10_REG_POWER_CTRL),
	RT_REG(TCPC_V10_REG_CC_STATUS),
	RT_REG(TCPC_V10_REG_POWER_STATUS),
	RT_REG(TCPC_V10_REG_FAULT_STATUS),
	RT_REG(TCPC_V10_REG_COMMAND),
	RT_REG(TCPC_V10_REG_MSG_HDR_INFO),
	RT_REG(TCPC_V10_REG_RX_DETECT),
	RT_REG(TCPC_V10_REG_RX_BYTE_CNT),
	RT_REG(TCPC_V10_REG_RX_BUF_FRAME_TYPE),
	RT_REG(TCPC_V10_REG_RX_HDR),
	RT_REG(TCPC_V10_REG_RX_DATA),
	RT_REG(TCPC_V10_REG_TRANSMIT),
	RT_REG(TCPC_V10_REG_TX_BYTE_CNT),
	RT_REG(TCPC_V10_REG_TX_HDR),
	RT_REG(TCPC_V10_REG_TX_DATA),
	RT_REG(HUSB311H_REG_BMC_CTRL),
	RT_REG(HUSB311H_REG_BMCIO_RXDZSEL),
	RT_REG(HUSB311H_REG_VCONN_CLIMITEN),
	RT_REG(HUSB311H_REG_RT_STATUS),
	RT_REG(HUSB311H_REG_RT_INT),
	RT_REG(HUSB311H_REG_RT_MASK),
	RT_REG(HUSB311H_REG_IDLE_CTRL),
	RT_REG(HUSB311H_REG_INTRST_CTRL),
	RT_REG(HUSB311H_REG_WATCHDOG_CTRL),
	RT_REG(HUSB311H_REG_I2CRST_CTRL),
	RT_REG(HUSB311H_REG_SWRESET),
	RT_REG(HUSB311H_REG_TTCPC_FILTER),
	RT_REG(HUSB311H_REG_DRP_TOGGLE_CYCLE),
	RT_REG(HUSB311H_REG_DRP_DUTY_CTRL),
	RT_REG(HUSB311H_REG_BMCIO_RXDZEN),
	RT_REG(HUSB311H_REG_UNLOCK_PW_2),
	RT_REG(HUSB311H_REG_EFUSE5),
};
#define HUSB311_CHIP_REGMAP_SIZE ARRAY_SIZE(husb311_chip_regmap)

#endif /* CONFIG_RT_REGMAP */

static int husb311_read_device(void *client, u32 reg, int len, void *dst)
{
	struct i2c_client *i2c = client;
	int ret = 0, count = 5;
	u64 t1 = 0, t2 = 0;

	while (1) {
		t1 = local_clock();
		ret = i2c_smbus_read_i2c_block_data(i2c, reg, len, dst);
		if (ret >= 0 && ret != len)
			ret = -EIO;
		t2 = local_clock();
		HUSB311_INFO("%s del = %lluus, reg = %02X, len = %d\n",
			    __func__, (t2 - t1) / NSEC_PER_USEC, reg, len);
		if (ret < 0 && count > 1)
			count--;
		else
			break;
		udelay(100);
	}
	return ret;
}

static int husb311_write_device(void *client, u32 reg, int len, const void *src)
{
	struct i2c_client *i2c = client;
	int ret = 0, count = 5;
	u64 t1 = 0, t2 = 0;

	while (1) {
		t1 = local_clock();
		ret = i2c_smbus_write_i2c_block_data(i2c, reg, len, src);
		t2 = local_clock();
		HUSB311_INFO("%s del = %lluus, reg = %02X, len = %d\n",
			    __func__, (t2 - t1) / NSEC_PER_USEC, reg, len);
		if (ret < 0 && count > 1)
			count--;
		else
			break;
		udelay(100);
	}
	return ret;
}

static int husb311_reg_read(struct i2c_client *i2c, u8 reg)
{
	struct husb311_chip *chip = i2c_get_clientdata(i2c);
	u8 val = 0;
	int ret = 0;

#ifdef CONFIG_RT_REGMAP
	ret = rt_regmap_block_read(chip->m_dev, reg, 1, &val);
#else
	ret = husb311_read_device(chip->client, reg, 1, &val);
#endif /* CONFIG_RT_REGMAP */
	if (ret < 0) {
		dev_err(chip->dev, "husb311 reg read fail\n");
		return ret;
	}
	return val;
}

static int husb311_reg_write(struct i2c_client *i2c, u8 reg, const u8 data)
{
	struct husb311_chip *chip = i2c_get_clientdata(i2c);
	int ret = 0;

#ifdef CONFIG_RT_REGMAP
	ret = rt_regmap_block_write(chip->m_dev, reg, 1, &data);
#else
	ret = husb311_write_device(chip->client, reg, 1, &data);
#endif /* CONFIG_RT_REGMAP */
	if (ret < 0)
		dev_err(chip->dev, "husb311 reg write fail\n");
	return ret;
}

static int husb311_block_read(struct i2c_client *i2c,
			u8 reg, int len, void *dst)
{
	struct husb311_chip *chip = i2c_get_clientdata(i2c);
	int ret = 0;
#ifdef CONFIG_RT_REGMAP
	ret = rt_regmap_block_read(chip->m_dev, reg, len, dst);
#else
	ret = husb311_read_device(chip->client, reg, len, dst);
#endif /* #ifdef CONFIG_RT_REGMAP */
	if (ret < 0)
		dev_err(chip->dev, "husb311 block read fail\n");
	return ret;
}

static int husb311_block_write(struct i2c_client *i2c,
			u8 reg, int len, const void *src)
{
	struct husb311_chip *chip = i2c_get_clientdata(i2c);
	int ret = 0;
#ifdef CONFIG_RT_REGMAP
	ret = rt_regmap_block_write(chip->m_dev, reg, len, src);
#else
	ret = husb311_write_device(chip->client, reg, len, src);
#endif /* #ifdef CONFIG_RT_REGMAP */
	if (ret < 0)
		dev_err(chip->dev, "husb311 block write fail\n");
	return ret;
}

static int32_t husb311_write_word(struct i2c_client *client,
					uint8_t reg_addr, uint16_t data)
{
	int ret;

	/* don't need swap */
	ret = husb311_block_write(client, reg_addr, 2, (uint8_t *)&data);
	return ret;
}

static int32_t husb311_read_word(struct i2c_client *client,
					uint8_t reg_addr, uint16_t *data)
{
	int ret;

	/* don't need swap */
	ret = husb311_block_read(client, reg_addr, 2, (uint8_t *)data);
	return ret;
}

static inline int husb311_i2c_write8(
	struct tcpc_device *tcpc, u8 reg, const u8 data)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);

	return husb311_reg_write(chip->client, reg, data);
}

static inline int husb311_i2c_write16(
		struct tcpc_device *tcpc, u8 reg, const u16 data)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);

	return husb311_write_word(chip->client, reg, data);
}

static inline int husb311_i2c_read8(struct tcpc_device *tcpc, u8 reg)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);

	return husb311_reg_read(chip->client, reg);
}

static inline int husb311_i2c_read16(
	struct tcpc_device *tcpc, u8 reg)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
	u16 data;
	int ret;

	ret = husb311_read_word(chip->client, reg, &data);
	if (ret < 0)
		return ret;
	return data;
}

#ifdef CONFIG_RT_REGMAP
static struct rt_regmap_fops husb311_regmap_fops = {
	.read_device = husb311_read_device,
	.write_device = husb311_write_device,
};
#endif /* CONFIG_RT_REGMAP */

static int husb311_regmap_init(struct husb311_chip *chip)
{
#ifdef CONFIG_RT_REGMAP
	struct rt_regmap_properties *props;
	char name[32];

	props = devm_kzalloc(chip->dev, sizeof(*props), GFP_KERNEL);
	if (!props)
		return -ENOMEM;

	props->register_num = HUSB311_CHIP_REGMAP_SIZE;
	props->rm = husb311_chip_regmap;

	props->rt_regmap_mode = RT_MULTI_BYTE |
				RT_IO_PASS_THROUGH | RT_DBG_SPECIAL;
	snprintf(name, sizeof(name), "husb311-%02x", chip->client->addr);

	props->name = devm_kstrdup(chip->dev, name, GFP_KERNEL);
	props->aliases = props->name;

	if ((!props->name) || (!props->aliases))
		return -ENOMEM;

	props->io_log_en = 0;

	chip->m_dev = rt_regmap_device_register(props,
			&husb311_regmap_fops, chip->dev, chip->client, chip);
	if (!chip->m_dev) {
		dev_err(chip->dev, "husb311 chip rt_regmap register fail\n");
		return -EINVAL;
	}
#endif
	return 0;
}

static int husb311_regmap_deinit(struct husb311_chip *chip)
{
#ifdef CONFIG_RT_REGMAP
	rt_regmap_device_unregister(chip->m_dev);
#endif
	return 0;
}

static inline int husb311_software_reset(struct tcpc_device *tcpc)
{
	int ret = husb311_i2c_write8(tcpc, HUSB311H_REG_SWRESET, 1);
#ifdef CONFIG_RT_REGMAP
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
#endif /* CONFIG_RT_REGMAP */

	if (ret < 0)
		return ret;
#ifdef CONFIG_RT_REGMAP
	rt_regmap_cache_reload(chip->m_dev);
#endif /* CONFIG_RT_REGMAP */
	usleep_range(1000, 2000);
	return 0;
}

/*
 * Hynetek HUSB311 driver 2.0.5_G workaround, matching OEM 08a04d54-08a04e70:
 * lower the VBUS-present threshold by 60 mV (2 LSBs of EFUSE5 VBUS_CAL).
 * Errors are logged and non-fatal; test mode is always re-locked.
 */
static void husb311_init_vbus_cal(struct tcpc_device *tcpc)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
	const u8 en_test_mode[] = { 0x86, 0x62 };
	const u8 dis_test_mode[] = { 0x00, 0x00 };
	u8 data;
	s8 cal;
	int raw;
	int ret;
	int unlock_ret, lock_ret, rb, rb2;

	unlock_ret = husb311_block_write(chip->client, HUSB311H_REG_UNLOCK_PW_2,
				  sizeof(en_test_mode), en_test_mode);
	if (unlock_ret < 0)
		dev_notice(chip->dev,
			   "JD_K235 vbus_cal unlock fail ret=%d\n", unlock_ret);

	raw = husb311_reg_read(chip->client, HUSB311H_REG_EFUSE5);
	if (raw < 0) {
		dev_notice(chip->dev,
			   "JD_K235 vbus_cal read fail ret=%d\n", raw);
		goto out;
	}

	data = (raw & HUSB311H_REG_M_VBUS_CAL) >>
		HUSB311H_REG_S_VBUS_CAL;
	cal = (data & BIT(2)) ? (s8)(data | GENMASK(7, 3)) : (s8)data;
	cal -= 2;
	if (cal < HUSB311H_REG_MIN_VBUS_CAL)
		cal = HUSB311H_REG_MIN_VBUS_CAL;
	data = ((u8)cal << HUSB311H_REG_S_VBUS_CAL) |
		((u8)raw & GENMASK(4, 0));

	ret = husb311_reg_write(chip->client, HUSB311H_REG_EFUSE5, data);
	if (ret < 0) {
		dev_notice(chip->dev,
			   "JD_K235 vbus_cal write fail ret=%d\n", ret);
		goto out;
	}
	rb = husb311_reg_read(chip->client, HUSB311H_REG_EFUSE5);
	pr_info("JD_K236 vbus_cal raw=0x%02x cal=%d out=0x%02x rb=0x%02x rb_rc=%d unlock_ret=%d\n",
		raw, cal, data, rb & 0xff, rb, unlock_ret);

out:
	lock_ret = husb311_block_write(chip->client, HUSB311H_REG_UNLOCK_PW_2,
				  sizeof(dis_test_mode), dis_test_mode);
	if (lock_ret < 0)
		dev_notice(chip->dev,
			   "JD_K235 vbus_cal lock fail ret=%d\n", lock_ret);
	rb2 = husb311_reg_read(chip->client, HUSB311H_REG_EFUSE5);
	pr_info("JD_K236 vbus_cal locked_rb=0x%02x rc=%d lock_ret=%d\n",
		rb2 & 0xff, rb2, lock_ret);
}

static int husb311_init_alert_mask(struct tcpc_device *tcpc)
{
	uint16_t mask;
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);

	mask = TCPC_V10_REG_ALERT_CC_STATUS | TCPC_V10_REG_ALERT_POWER_STATUS;

#ifdef CONFIG_USB_POWER_DELIVERY
	/* Need to handle RX overflow */
	mask |= TCPC_V10_REG_ALERT_TX_SUCCESS | TCPC_V10_REG_ALERT_TX_DISCARDED
			| TCPC_V10_REG_ALERT_TX_FAILED
			| TCPC_V10_REG_ALERT_RX_HARD_RST
			| TCPC_V10_REG_ALERT_RX_STATUS
			| TCPC_V10_REG_RX_OVERFLOW;
#endif

	mask |= TCPC_REG_ALERT_FAULT;

	return husb311_write_word(chip->client, TCPC_V10_REG_ALERT_MASK, mask);
}

static int husb311_init_power_status_mask(struct tcpc_device *tcpc)
{
	const uint8_t mask = TCPC_V10_REG_POWER_STATUS_VBUS_PRES;

	return husb311_i2c_write8(tcpc,
			TCPC_V10_REG_POWER_STATUS_MASK, mask);
}

static int husb311_init_fault_mask(struct tcpc_device *tcpc)
{
	/* Stock 08a04f4c uses 0x82. */
	const uint8_t mask = 0x82;

	return husb311_i2c_write8(tcpc,
			TCPC_V10_REG_FAULT_STATUS_MASK, mask);
}

static int husb311_init_rt_mask(struct tcpc_device *tcpc)
{
	u8 mask = HUSB311H_REG_M_VBUS_80;

	if (tcpc->tcpc_flags & TCPC_FLAGS_CHECK_RA_DETACHE)
		mask |= HUSB311H_REG_M_RA_DETACH;
	if (tcpc->tcpc_flags & TCPC_FLAGS_LPM_WAKEUP_WATCHDOG)
		mask |= HUSB311H_REG_M_WAKEUP;
	return husb311_i2c_write8(tcpc, HUSB311H_REG_RT_MASK, mask);
}

static inline void husb311_poll_ctrl(struct husb311_chip *chip)
{
	cancel_delayed_work_sync(&chip->poll_work);

	if (atomic_read(&chip->poll_count) == 0) {
		atomic_inc(&chip->poll_count);
		cpu_idle_poll_ctrl(true);
	}

	schedule_delayed_work(
		&chip->poll_work, msecs_to_jiffies(40));
}

static void husb311_irq_work_handler(struct kthread_work *work)
{
	struct husb311_chip *chip =
			container_of(work, struct husb311_chip, irq_work);
	int regval = 0;
	int gpio_val, budget = 64;

	husb311_poll_ctrl(chip);
	/* make sure I2C bus had resumed */
	down(&chip->suspend_lock);
	tcpci_lock_typec(chip->tcpc);

#ifdef DEBUG_GPIO
	gpio_set_value(DEBUG_GPIO, 1);
#endif

	do {
		regval = tcpci_alert(chip->tcpc);
		if (regval)
			break;
		gpio_val = gpio_get_value(chip->irq_gpio);
	} while (!gpio_val && --budget);
	if (!budget)
		dev_warn_ratelimited(chip->dev, "IRQ remains asserted\n");

	tcpci_unlock_typec(chip->tcpc);
	up(&chip->suspend_lock);

#ifdef DEBUG_GPIO
	gpio_set_value(DEBUG_GPIO, 1);
#endif
}

static void husb311_poll_work(struct work_struct *work)
{
	struct husb311_chip *chip = container_of(
		work, struct husb311_chip, poll_work.work);

	if (atomic_dec_and_test(&chip->poll_count))
		cpu_idle_poll_ctrl(false);
}

static irqreturn_t husb311_intr_handler(int irq, void *data)
{
	struct husb311_chip *chip = data;

	__pm_wakeup_event(chip->irq_wake_lock, HUSB311H_IRQ_WAKE_TIME);

#ifdef DEBUG_GPIO
	gpio_set_value(DEBUG_GPIO, 0);
#endif
	kthread_queue_work(&chip->irq_worker, &chip->irq_work);
	return IRQ_HANDLED;
}

static void husb311_release_irq(struct husb311_chip *chip)
{
	if (chip->irq_wake_enabled) {
		disable_irq_wake(chip->irq);
		chip->irq_wake_enabled = false;
	}
	if (chip->irq_requested) {
		free_irq(chip->irq, chip);
		chip->irq_requested = false;
	}
	if (chip->irq_worker_started) {
		kthread_flush_worker(&chip->irq_worker);
		kthread_stop(chip->irq_worker_task);
		chip->irq_worker_started = false;
	}
	cancel_delayed_work_sync(&chip->poll_work);
	if (atomic_xchg(&chip->poll_count, 0))
		cpu_idle_poll_ctrl(false);
}

static int husb311_init_alert(struct tcpc_device *tcpc)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
	struct sched_param param = { .sched_priority = MAX_RT_PRIO - 1 };
	int ret;
	char *name;

	ret = husb311_write_word(chip->client, TCPC_V10_REG_ALERT_MASK, 0);
	if (ret < 0)
		return ret;
	ret = husb311_write_word(chip->client, TCPC_V10_REG_ALERT, 0xffff);
	if (ret < 0)
		return ret;
	name = devm_kasprintf(chip->dev, GFP_KERNEL, "%s-IRQ",
			     chip->tcpc_desc->name);
	if (!name)
		return -ENOMEM;

	pr_info("%s name = %s, gpio = %d\n", __func__,
				chip->tcpc_desc->name, chip->irq_gpio);

	ret = devm_gpio_request(chip->dev, chip->irq_gpio, name);
#ifdef DEBUG_GPIO
	gpio_request(DEBUG_GPIO, "debug_latency_pin");
	gpio_direction_output(DEBUG_GPIO, 1);
#endif
	if (ret < 0) {
		pr_err("Error: failed to request GPIO%d (ret = %d)\n",
		chip->irq_gpio, ret);
		goto init_alert_err;
	}

	ret = gpio_direction_input(chip->irq_gpio);
	if (ret < 0) {
		pr_err("Error: failed to set GPIO%d as input pin(ret = %d)\n",
		chip->irq_gpio, ret);
		goto init_alert_err;
	}

	chip->irq = gpio_to_irq(chip->irq_gpio);
	if (chip->irq <= 0) {
		pr_err("%s gpio to irq fail, chip->irq(%d)\n",
						__func__, chip->irq);
		return chip->irq ?: -EINVAL;
	}

	pr_info("%s : IRQ number = %d\n", __func__, chip->irq);

	kthread_init_worker(&chip->irq_worker);
	chip->irq_worker_task = kthread_run(kthread_worker_fn,
			&chip->irq_worker, "%s", chip->tcpc_desc->name);
	if (IS_ERR(chip->irq_worker_task)) {
		pr_err("Error: Could not create tcpc task\n");
		return PTR_ERR(chip->irq_worker_task);
	}

	chip->irq_worker_started = true;
	sched_setscheduler(chip->irq_worker_task, SCHED_FIFO, &param);
	kthread_init_work(&chip->irq_work, husb311_irq_work_handler);

	ret = request_irq(chip->irq, husb311_intr_handler,
		IRQF_TRIGGER_FALLING | IRQF_NO_THREAD, name, chip);
	if (ret < 0) {
		pr_err("Error: failed to request irq%d (gpio = %d, ret = %d)\n",
			chip->irq, chip->irq_gpio, ret);
		kthread_stop(chip->irq_worker_task);
		chip->irq_worker_started = false;
		return ret;
	}
	chip->irq_requested = true;

	ret = enable_irq_wake(chip->irq);
	if (ret < 0) {
		husb311_release_irq(chip);
		return ret;
	}
	chip->irq_wake_enabled = true;
	return 0;
init_alert_err:
	return ret;
}

int husb311_alert_status_clear(struct tcpc_device *tcpc, uint32_t mask)
{
	int ret;
	uint16_t mask_t1;

#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
	uint8_t mask_t2;
#endif

	/* Write 1 clear */
	mask_t1 = (uint16_t) mask;
	if (mask_t1) {
		ret = husb311_i2c_write16(tcpc, TCPC_V10_REG_ALERT, mask_t1);
		if (ret < 0)
			return ret;
	}

#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
	mask_t2 = mask >> 16;
	if (mask_t2) {
		ret = husb311_i2c_write8(tcpc, HUSB311H_REG_RT_INT, mask_t2);
		if (ret < 0)
			return ret;
	}
#endif

	return 0;
}

static int husb311h_set_clock_gating(struct tcpc_device *tcpc, bool en)
{
	int ret;

	if (!en)
		return 0;
	/* OEM 08a0624c, 08a0628c. No private clock register writes. */
	ret = husb311_alert_status_clear(tcpc, TCPC_REG_ALERT_RX_ALL_MASK);
	if (ret < 0)
		return ret;
	return husb311_alert_status_clear(tcpc, TCPC_REG_ALERT_RX_ALL_MASK);
}

static inline int husb311h_init_cc_params(
			struct tcpc_device *tcpc, uint8_t cc_res)
{
	int rv = 0;

#ifdef CONFIG_USB_POWER_DELIVERY
	/*
	 * K308: OEM get_cc (0xffffff8008a05254..0x8a052d8) programs
	 * RXDZEN/RXDZSEL on every CC evaluation, independent of
	 * CONFIG_USB_PD_SNK_DFT_NO_GOOD_CRC.
	 */
	uint8_t en, sel;

	if (cc_res == TYPEC_CC_VOLT_SNK_DFT) {	/* 0.55 */
		en = 0;
		sel = 0x81;
	} else {	/* 0.4 & 0.7 */
		en = 1;
		sel = 0x80;
	}

	rv = husb311_i2c_write8(tcpc, HUSB311H_REG_BMCIO_RXDZEN, en);
	if (rv == 0)
		rv = husb311_i2c_write8(tcpc, HUSB311H_REG_BMCIO_RXDZSEL, sel);
#endif	/* CONFIG_USB_POWER_DELIVERY */

	return rv;
}

static int husb311_tcpc_init(struct tcpc_device *tcpc, bool sw_reset)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
	int ret;

	if (sw_reset) {
		ret = husb311_software_reset(tcpc);
		if (ret < 0)
			return ret;
	}
	/* OEM 08a04bd0: use the DID read after the probe reset. */
	if (chip->chip_id) {
		ret = husb311_i2c_write8(tcpc, HUSB311H_REG_I2CRST_CTRL, 0x8f);
		if (ret < 0)
			return ret;
	}
	/* Rd on both CC pins. The first test build is sink-only. */
	ret = husb311_i2c_write8(tcpc, TCPC_V10_REG_ROLE_CTRL, 0x0a);
	if (ret < 0)
		return ret;
	ret = husb311_i2c_write8(tcpc, HUSB311H_REG_TTCPC_FILTER, 10);
	if (ret < 0)
		return ret;
	ret = husb311_i2c_write8(tcpc, HUSB311H_REG_DRP_TOGGLE_CYCLE, 4);
	if (ret < 0)
		return ret;
	ret = husb311_i2c_write16(tcpc, HUSB311H_REG_DRP_DUTY_CTRL, 330);
	if (ret < 0)
		return ret;
	ret = husb311_i2c_write8(tcpc, HUSB311H_REG_VCONN_CLIMITEN, 1);
	if (ret < 0)
		return ret;
	if (!sw_reset) {
		ret = husb311h_set_clock_gating(tcpc, true);
		if (ret < 0)
			return ret;
	}
	ret = husb311_alert_status_clear(tcpc, 0xffffffff);
	if (ret < 0)
		return ret;
	husb311_init_vbus_cal(tcpc);
	ret = husb311_init_power_status_mask(tcpc);
	if (ret < 0)
		return ret;
	ret = husb311_init_alert_mask(tcpc);
	if (ret < 0)
		return ret;
	ret = husb311_init_fault_mask(tcpc);
	if (ret < 0)
		return ret;
	ret = husb311_init_rt_mask(tcpc);
	if (ret < 0)
		return ret;
	ret = husb311_i2c_write8(tcpc, HUSB311H_REG_IDLE_CTRL, 0x38);
	if (ret < 0)
		return ret;
	usleep_range(1000, 2000);
	{
		int rb3 = husb311_i2c_read8(tcpc, HUSB311H_REG_EFUSE5);
		pr_info("JD_K236 vbus_cal idle_rb=0x%02x rc=%d\n", rb3 & 0xff, rb3);
	}
	pr_info("HUSB311 sink init complete flags=%#x\n", tcpc->tcpc_flags);
	return 0;
}

static inline int husb311_fault_status_vconn_ov(struct tcpc_device *tcpc)
{
	int ret;

	ret = husb311_i2c_read8(tcpc, HUSB311H_REG_BMC_CTRL);
	if (ret < 0)
		return ret;

	ret &= ~HUSB311H_REG_DISCHARGE_EN;
	return husb311_i2c_write8(tcpc, HUSB311H_REG_BMC_CTRL, ret);
}

int husb311_fault_status_clear(struct tcpc_device *tcpc, uint8_t status)
{
	int ret;

	if (status & TCPC_V10_REG_FAULT_STATUS_VCONN_OV) {
		ret = husb311_fault_status_vconn_ov(tcpc);
		if (ret < 0)
			return ret;
	}
	return husb311_i2c_write8(tcpc, TCPC_V10_REG_FAULT_STATUS, status);
}

int husb311_get_alert_mask(struct tcpc_device *tcpc, uint32_t *mask)
{
	int ret;
#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
	uint8_t v2;
#endif

	ret = husb311_i2c_read16(tcpc, TCPC_V10_REG_ALERT_MASK);
	if (ret < 0)
		return ret;

	*mask = (uint16_t) ret;

#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
	ret = husb311_i2c_read8(tcpc, HUSB311H_REG_RT_MASK);
	if (ret < 0)
		return ret;

	v2 = (uint8_t) ret;
	*mask |= v2 << 16;
#endif

	return 0;
}

int husb311_get_alert_status(struct tcpc_device *tcpc, uint32_t *alert)
{
	int ret;
#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
	uint8_t v2;
#endif

	ret = husb311_i2c_read16(tcpc, TCPC_V10_REG_ALERT);
	if (ret < 0)
		return ret;

	*alert = (uint16_t) ret;

#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
	ret = husb311_i2c_read8(tcpc, HUSB311H_REG_RT_INT);
	if (ret < 0)
		return ret;

	v2 = (uint8_t) ret;
	*alert |= v2 << 16;
#endif

	return 0;
}

static int husb311_get_power_status(
		struct tcpc_device *tcpc, uint16_t *pwr_status)
{
	int ret;

	ret = husb311_i2c_read8(tcpc, TCPC_V10_REG_POWER_STATUS);
	if (ret < 0)
		return ret;

	*pwr_status = 0;

	if (ret & TCPC_V10_REG_POWER_STATUS_VBUS_PRES)
		*pwr_status |= TCPC_REG_POWER_STATUS_VBUS_PRES;

#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
	ret = husb311_i2c_read8(tcpc, HUSB311H_REG_RT_STATUS);
	if (ret < 0)
		return ret;

	if (ret & HUSB311H_REG_VBUS_80)
		*pwr_status |= TCPC_REG_POWER_STATUS_EXT_VSAFE0V;
#endif
	return 0;
}

int husb311_get_fault_status(struct tcpc_device *tcpc, uint8_t *status)
{
	int ret;

	ret = husb311_i2c_read8(tcpc, TCPC_V10_REG_FAULT_STATUS);
	if (ret < 0)
		return ret;
	*status = (uint8_t) ret;
	return 0;
}

static int husb311_get_cc(struct tcpc_device *tcpc, int *cc1, int *cc2)
{
	int status, role_ctrl, cc_role;
	bool act_as_sink, act_as_drp;

	status = husb311_i2c_read8(tcpc, TCPC_V10_REG_CC_STATUS);
	if (status < 0)
		return status;

	role_ctrl = husb311_i2c_read8(tcpc, TCPC_V10_REG_ROLE_CTRL);
	if (role_ctrl < 0)
		return role_ctrl;

	if (status & TCPC_V10_REG_CC_STATUS_DRP_TOGGLING) {
		*cc1 = TYPEC_CC_DRP_TOGGLING;
		*cc2 = TYPEC_CC_DRP_TOGGLING;
		return 0;
	}

	*cc1 = TCPC_V10_REG_CC_STATUS_CC1(status);
	*cc2 = TCPC_V10_REG_CC_STATUS_CC2(status);

	act_as_drp = TCPC_V10_REG_ROLE_CTRL_DRP & role_ctrl;

	if (act_as_drp) {
		act_as_sink = TCPC_V10_REG_CC_STATUS_DRP_RESULT(status);
	} else {
		if (tcpc->typec_polarity)
			cc_role = TCPC_V10_REG_CC_STATUS_CC2(role_ctrl);
		else
			cc_role = TCPC_V10_REG_CC_STATUS_CC1(role_ctrl);
		if (cc_role == TYPEC_CC_RP)
			act_as_sink = false;
		else
			act_as_sink = true;
	}

	/*
	 * If status is not open, then OR in termination to convert to
	 * enum tcpc_cc_voltage_status.
	 */

	if (*cc1 != TYPEC_CC_VOLT_OPEN)
		*cc1 |= (act_as_sink << 2);

	if (*cc2 != TYPEC_CC_VOLT_OPEN)
		*cc2 |= (act_as_sink << 2);

	return husb311h_init_cc_params(tcpc,
			tcpc->typec_polarity ? *cc2 : *cc1);
}

#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
static int husb311_enable_vsafe0v_detect(
	struct tcpc_device *tcpc, bool enable)
{
	int ret = husb311_i2c_read8(tcpc, HUSB311H_REG_RT_MASK);

	if (ret < 0)
		return ret;

	if (enable)
		ret |= HUSB311H_REG_M_VBUS_80;
	else
		ret &= ~HUSB311H_REG_M_VBUS_80;

	return husb311_i2c_write8(tcpc, HUSB311H_REG_RT_MASK, (uint8_t) ret);
}
#endif /* CONFIG_TCPC_VSAFE0V_DETECT_IC */

static int husb311_set_cc(struct tcpc_device *tcpc, int pull)
{
	int ret;
	uint8_t data;
	int rp_lvl = TYPEC_CC_PULL_GET_RP_LVL(pull), pull1, pull2;

	HUSB311_INFO("pull = 0x%02X\n", pull);
	pull = TYPEC_CC_PULL_GET_RES(pull);
	if (pull == TYPEC_CC_DRP) {
		data = TCPC_V10_REG_ROLE_CTRL_RES_SET(1, rp_lvl,
					      TYPEC_CC_RD, TYPEC_CC_RD);
		ret = husb311_i2c_write8(tcpc, TCPC_V10_REG_ROLE_CTRL, data);
		if (ret < 0)
			return ret;
#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
		ret = husb311_enable_vsafe0v_detect(tcpc, false);
		if (ret < 0)
			return ret;
#endif
		/* JD K137: stock writes COMMAND=0x99 (LOOK_CONNECTION) after DRP. */
		return husb311_i2c_write8(tcpc, TCPC_V10_REG_COMMAND,
					  TCPM_CMD_LOOK_CONNECTION);
	}
#ifdef CONFIG_USB_POWER_DELIVERY
	/* K228: OEM 08a05434 writes RXDZEN/RXDZSEL via init_cc_params(SNK_DFT)
	 * before ROLE_CTRL while a PR_SWAP is pending. */
	if (pull == TYPEC_CC_RD && tcpc->pd_wait_pr_swap_complete) {
		ret = husb311h_init_cc_params(tcpc, TYPEC_CC_VOLT_SNK_DFT);
		if (ret < 0)
			return ret;
	}
#endif
	pull1 = pull2 = pull;
	/* K228: OEM 08a05414 leaves the inactive CC OPEN while attached source. */
	if (pull == TYPEC_CC_RP && tcpc->typec_is_attached_src) {
		if (tcpc->typec_polarity)
			pull1 = TYPEC_CC_OPEN;
		else
			pull2 = TYPEC_CC_OPEN;
	}
	data = TCPC_V10_REG_ROLE_CTRL_RES_SET(0, rp_lvl, pull1, pull2);
	ret = husb311_i2c_write8(tcpc, TCPC_V10_REG_ROLE_CTRL, data);
	return ret;
}

static int husb311_set_polarity(struct tcpc_device *tcpc, int polarity)
{
	int data;

	data = husb311h_init_cc_params(tcpc,
		tcpc->typec_remote_cc[polarity]);
	if (data)
		return data;

	data = husb311_i2c_read8(tcpc, TCPC_V10_REG_TCPC_CTRL);
	if (data < 0)
		return data;

	data &= ~TCPC_V10_REG_TCPC_CTRL_PLUG_ORIENT;
	data |= polarity ? TCPC_V10_REG_TCPC_CTRL_PLUG_ORIENT : 0;

	return husb311_i2c_write8(tcpc, TCPC_V10_REG_TCPC_CTRL, data);
}

static int husb311_set_low_rp_duty(struct tcpc_device *tcpc, bool low_rp)
{
	uint16_t duty = low_rp ? TCPC_LOW_RP_DUTY : TCPC_NORMAL_RP_DUTY;

	return husb311_i2c_write16(tcpc, HUSB311H_REG_DRP_DUTY_CTRL, duty);
}

static int husb311_set_vconn(struct tcpc_device *tcpc, int enable)
{
	int rv;
	int data;

	/* K143: match stock husb311_set_vconn (no enable guard). */
	data = husb311_i2c_read8(tcpc, TCPC_V10_REG_POWER_CTRL);
	if (data < 0)
		return data;

	data &= ~TCPC_V10_REG_POWER_CTRL_VCONN;
	data |= enable ? TCPC_V10_REG_POWER_CTRL_VCONN : 0;

	rv = husb311_i2c_write8(tcpc, TCPC_V10_REG_POWER_CTRL, data);
	if (rv < 0)
		return rv;

	return husb311_i2c_write8(tcpc, HUSB311H_REG_IDLE_CTRL,
		HUSB311H_REG_IDLE_SET(0, 1, enable ? 0 : 1, 0));
}

#ifdef CONFIG_TCPC_LOW_POWER_MODE
static int husb311_is_low_power_mode(struct tcpc_device *tcpc)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
	int rv = husb311_i2c_read8(tcpc, HUSB311H_REG_BMC_CTRL);

	if (rv < 0)
		return rv;

	/* K311: align with OEM 0xffffff8008a05a9c..0x8a05b6c.
	 * chip_id 0 (our HUSB311H sample) reports low power as
	 * "OSC_EN cleared"; other revisions report LPEN (bit3).
	 */
	if (!chip->chip_id)
		return (rv & HUSB311H_REG_BMCIO_OSC_EN) == 0;

	return (rv & HUSB311H_REG_BMCIO_LPEN) != 0;
}

static int husb311_set_low_power_mode(
		struct tcpc_device *tcpc, bool en, int pull)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
	int ret = 0;
	uint8_t data;

	ret = husb311_i2c_write8(tcpc, HUSB311H_REG_IDLE_CTRL,
		HUSB311H_REG_IDLE_SET(0, 1, en ? 0 : 1, 0));
	if (ret < 0)
		return ret;
#ifdef CONFIG_TCPC_VSAFE0V_DETECT_IC
	ret = husb311_enable_vsafe0v_detect(tcpc, !en);
	if (ret < 0)
		return ret;
#endif /* CONFIG_TCPC_VSAFE0V_DETECT_IC */
	if (en) {
		if (chip->chip_id) {
			/* K314: OEM 0xffffff8008a05bf8: chip_id!=0 -> REG0x90=0x07 */
			data = HUSB311H_REG_BMCIO_BG_EN |
				HUSB311H_REG_VBUS_DET_EN | HUSB311H_REG_BMCIO_OSC_EN;
		} else {
			data = HUSB311H_REG_BMCIO_LPEN;

			if (pull & TYPEC_CC_RP)
				data |= HUSB311H_REG_BMCIO_LPRPRD;

#ifdef CONFIG_TYPEC_CAP_NORP_SRC
			data |= HUSB311H_REG_BMCIO_BG_EN | HUSB311H_REG_VBUS_DET_EN;
#endif
		}
	} else {
		data = HUSB311H_REG_BMCIO_BG_EN |
			HUSB311H_REG_VBUS_DET_EN | HUSB311H_REG_BMCIO_OSC_EN;
	}

	return husb311_i2c_write8(tcpc, HUSB311H_REG_BMC_CTRL, data);
}
#endif	/* CONFIG_TCPC_LOW_POWER_MODE */

#ifdef CONFIG_TCPC_WATCHDOG_EN
int husb311h_set_watchdog(struct tcpc_device *tcpc, bool en)
{
	return -EOPNOTSUPP;
}
#endif	/* CONFIG_TCPC_WATCHDOG_EN */

#ifdef CONFIG_TCPC_INTRST_EN
int husb311h_set_intrst(struct tcpc_device *tcpc, bool en)
{
	return -EOPNOTSUPP;
}
#endif	/* CONFIG_TCPC_INTRST_EN */

static int husb311_tcpc_deinit(struct tcpc_device *tcpc)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
	int ret;

	/* Never request DRP or source power on shutdown. */
	husb311_set_cc(tcpc, TYPEC_CC_OPEN);
	/* K308: align with OEM deinit 0xffffff8008a05884..0x8a05a9c. */
	ret = husb311_i2c_write8(tcpc, TCPC_V10_REG_ROLE_CTRL, 0x0f);
	if (ret < 0)
		dev_err(chip->dev, "K308: deinit ROLE_CTRL write failed: %d\n",
			ret);
	if (chip->chip_id) {
		ret = husb311_i2c_write8(tcpc, HUSB311H_REG_I2CRST_CTRL, 0x84);
		if (ret < 0)
			dev_err(chip->dev,
				"K308: deinit I2CRST write failed: %d\n", ret);
	} else {
		tcpci_alert_status_clear(tcpc, 0xffffff);
		husb311_i2c_write16(tcpc, TCPC_V10_REG_TCPC_CTRL, 0);
		husb311_i2c_write8(tcpc, TCPC_V10_REG_FAULT_CTRL, 0);
		husb311_i2c_write8(tcpc, HUSB311H_REG_RT_MASK, 0);
		husb311_i2c_write8(tcpc, HUSB311H_REG_BMC_CTRL, 0);
	}
	ret = husb311_i2c_write8(tcpc, HUSB311H_REG_INTRST_CTRL, 0x80);
	if (ret < 0)
		dev_err(chip->dev, "K308: deinit INTRST write failed: %d\n",
			ret);
#ifdef CONFIG_RT_REGMAP
	rt_regmap_cache_reload(chip->m_dev);
#endif /* CONFIG_RT_REGMAP */

	return 0;
}

#ifdef CONFIG_USB_POWER_DELIVERY
static int husb311_set_msg_header(
	struct tcpc_device *tcpc, uint8_t power_role, uint8_t data_role)
{
	uint8_t msg_hdr = TCPC_V10_REG_MSG_HDR_INFO_SET(
		data_role, power_role);

	return husb311_i2c_write8(
		tcpc, TCPC_V10_REG_MSG_HDR_INFO, msg_hdr);
}

static int husb311_protocol_reset(struct tcpc_device *tcpc)
{
	/* Stock 08a05f54 has no private protocol reset. */
	return 0;
}

static int husb311_set_rx_enable(struct tcpc_device *tcpc, uint8_t enable)
{
	int ret;

	/* Match stock 08a05d60: write RX_DETECT, gate clock on disable only. */
	ret = husb311_i2c_write8(tcpc, TCPC_V10_REG_RX_DETECT, enable);
	if ((ret == 0) && (!enable))
		ret = husb311h_set_clock_gating(tcpc, true);

	return ret;
}

static int husb311_get_message(struct tcpc_device *tcpc, uint32_t *payload,
			uint16_t *msg_head, enum tcpm_transmit_type *frame_type)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
	int rv;
	uint8_t type, cnt = 0;
	uint8_t buf[4];
	const uint16_t alert_rx =
		TCPC_V10_REG_ALERT_RX_STATUS|TCPC_V10_REG_RX_OVERFLOW;

	rv = husb311_block_read(chip->client,
			TCPC_V10_REG_RX_BYTE_CNT, 4, buf);
	if (rv < 0) {
		/* K313: OEM 08a05e74-08a05e84 logs the error and still clears
		 * the RX alerts before returning rv; do not leave RX_STATUS set. */
		pr_err("K313: get_message header read failed: %d\n", rv);
		tcpci_alert_status_clear(tcpc, alert_rx);
		return rv;
	}
	cnt = buf[0];
	type = buf[1];
	*msg_head = buf[2] | ((u16)buf[3] << 8);
	/*
	 * K308: OEM 0xffffff8008a05f24 re-initializes the TCPC and returns
	 * -1 when RX_BYTE_CNT reads back an empty message header.
	 */
	if (*msg_head == 0) {
		tcpci_init(tcpc, true);
		pr_info("K308: empty RX message header, tcpc re-init\n");
		tcpci_alert_status_clear(tcpc, alert_rx);
		return -1;
	}
	/* K313: OEM 08a05e9c-08a05ee0 only reads payload when cnt >= 4;
	 * it does not reject cnt < 3 (returns success with header only).
	 * Keep the > 31 guard so a corrupt count cannot overflow payload. */
	if (cnt > 31) {
		tcpci_alert_status_clear(tcpc, alert_rx);
		return -EPROTO;
	}

	/* TCPC 1.0 ==> no need to subtract the size of msg_head */
	if (rv >= 0 && cnt > 3) {
		cnt -= 3; /* MSG_HDR */
		rv = husb311_block_read(chip->client, TCPC_V10_REG_RX_DATA, cnt,
				(uint8_t *) payload);
	}

	*frame_type = (enum tcpm_transmit_type) type;

	/* Read complete, clear RX status alert bit */
	tcpci_alert_status_clear(tcpc, alert_rx);

	/*mdelay(1); */
	return rv;
}

static int husb311_set_bist_carrier_mode(
	struct tcpc_device *tcpc, uint8_t pattern)
{
	/* Don't support this function */
	return 0;
}

#ifdef CONFIG_USB_PD_RETRY_CRC_DISCARD
static int husb311_retransmit(struct tcpc_device *tcpc)
{
	/* Match stock 08a06174: retransmit SOP with current retry count. */
	return husb311_i2c_write8(tcpc, TCPC_V10_REG_TRANSMIT,
			TCPC_V10_REG_TRANSMIT_SET(
			tcpc->pd_retry_count, TCPC_TX_SOP));
}
#endif

#pragma pack(push, 1)
struct tcpc_transmit_packet {
	uint8_t cnt;
	uint16_t msg_header;
	uint8_t data[sizeof(uint32_t)*7];
};
#pragma pack(pop)

static int husb311_transmit(struct tcpc_device *tcpc,
	enum tcpm_transmit_type type, uint16_t header, const uint32_t *data)
{
	struct husb311_chip *chip = tcpc_get_dev_data(tcpc);
	int rv;
	int data_cnt;
	struct tcpc_transmit_packet packet;

	/* Match stock 08a05f5c / rt1711_transmit. */
	if (type < TCPC_TX_HARD_RESET) {
		data_cnt = sizeof(uint32_t) * PD_HEADER_CNT(header);

		packet.cnt = data_cnt + sizeof(uint16_t);
		packet.msg_header = header;

		if (data_cnt > 0)
			memcpy(packet.data, (uint8_t *) data, data_cnt);

		rv = husb311_block_write(chip->client,
				TCPC_V10_REG_TX_BYTE_CNT,
				packet.cnt + 1, (uint8_t *) &packet);
		if (rv < 0)
			return rv;
	}

	rv = husb311_i2c_write8(tcpc, TCPC_V10_REG_TRANSMIT,
			TCPC_V10_REG_TRANSMIT_SET(
			tcpc->pd_retry_count, type));
	return rv;
}

static int husb311_set_bist_test_mode(struct tcpc_device *tcpc, bool en)
{
	int data;

	data = husb311_i2c_read8(tcpc, TCPC_V10_REG_TCPC_CTRL);
	if (data < 0)
		return data;

	data &= ~TCPC_V10_REG_TCPC_CTRL_BIST_TEST_MODE;
	data |= en ? TCPC_V10_REG_TCPC_CTRL_BIST_TEST_MODE : 0;

	return husb311_i2c_write8(tcpc, TCPC_V10_REG_TCPC_CTRL, data);
}
#endif /* CONFIG_USB_POWER_DELIVERY */

static struct tcpc_ops husb311_tcpc_ops = {
	.init = husb311_tcpc_init,
	.alert_status_clear = husb311_alert_status_clear,
	.fault_status_clear = husb311_fault_status_clear,
	.get_alert_mask = husb311_get_alert_mask,
	.get_alert_status = husb311_get_alert_status,
	.get_power_status = husb311_get_power_status,
	.get_fault_status = husb311_get_fault_status,
	.get_cc = husb311_get_cc,
	.set_cc = husb311_set_cc,
	.set_polarity = husb311_set_polarity,
	.set_low_rp_duty = husb311_set_low_rp_duty,
	.set_vconn = husb311_set_vconn,
	.deinit = husb311_tcpc_deinit,

#ifdef CONFIG_TCPC_LOW_POWER_MODE
	.is_low_power_mode = husb311_is_low_power_mode,
	.set_low_power_mode = husb311_set_low_power_mode,
#endif	/* CONFIG_TCPC_LOW_POWER_MODE */

#ifdef CONFIG_TCPC_WATCHDOG_EN
	.set_watchdog = husb311h_set_watchdog,
#endif	/* CONFIG_TCPC_WATCHDOG_EN */

#ifdef CONFIG_TCPC_INTRST_EN
	.set_intrst = husb311h_set_intrst,
#endif	/* CONFIG_TCPC_INTRST_EN */

#ifdef CONFIG_USB_POWER_DELIVERY
	.set_msg_header = husb311_set_msg_header,
	.set_rx_enable = husb311_set_rx_enable,
	.protocol_reset = husb311_protocol_reset,
	.get_message = husb311_get_message,
	.transmit = husb311_transmit,
	.set_bist_test_mode = husb311_set_bist_test_mode,
	.set_bist_carrier_mode = husb311_set_bist_carrier_mode,
#endif	/* CONFIG_USB_POWER_DELIVERY */

#ifdef CONFIG_USB_PD_RETRY_CRC_DISCARD
	.retransmit = husb311_retransmit,
#endif	/* CONFIG_USB_PD_RETRY_CRC_DISCARD */
};

/*
 * In some platform pr_info may spend too much time on printing debug message.
 * So we use this function to test the printk performance.
 * If your platform cannot not pass this check function, please config
 * PD_DBG_INFO, this will provide the threaded debug message for you.
 */
#if TCPC_ENABLE_ANYMSG
static void check_printk_performance(void)
{
	int i;
	u64 t1, t2;
	u32 nsrem;

#ifdef CONFIG_PD_DBG_INFO
	for (i = 0; i < 10; i++) {
		t1 = local_clock();
		pd_dbg_info("%d\n", i);
		t2 = local_clock();
		t2 -= t1;
		nsrem = do_div(t2, 1000000000);
		pd_dbg_info("pd_dbg_info : t2-t1 = %lu\n",
				(unsigned long)nsrem / 1000);
	}
	for (i = 0; i < 10; i++) {
		t1 = local_clock();
		pr_info("%d\n", i);
		t2 = local_clock();
		t2 -= t1;
		nsrem = do_div(t2, 1000000000);
		pr_info("pr_info : t2-t1 = %lu\n",
				(unsigned long)nsrem / 1000);
	}
#else
	for (i = 0; i < 10; i++) {
		t1 = local_clock();
		pr_info("%d\n", i);
		t2 = local_clock();
		t2 -= t1;
		nsrem = do_div(t2, 1000000000);
		pr_info("t2-t1 = %lu\n",
				(unsigned long)nsrem /  1000);
		PD_BUG_ON(nsrem > 100*1000);
	}
#endif /* CONFIG_PD_DBG_INFO */
}
#endif /* TCPC_ENABLE_ANYMSG */

static int husb311_tcpcdev_init(struct husb311_chip *chip, struct device *dev)
{
	struct tcpc_desc *desc;
	struct device_node *np = dev->of_node;
	u32 val;
	const char *name = "default";

	dev_info(dev, "%s\n", __func__);

	desc = devm_kzalloc(dev, sizeof(*desc), GFP_KERNEL);
	if (!desc)
		return -ENOMEM;
	/* JD K137: match stock DT role_def (TrySRC) instead of forced sink-only. */
	desc->role_def = TYPEC_ROLE_TRY_SRC;
	if (of_property_read_u32(np, "tcpc,role_def", &val) >= 0 &&
	    val > TYPEC_ROLE_UNKNOWN && val < TYPEC_ROLE_NR)
		desc->role_def = val;

	if (of_property_read_u32(np, "tcpc,notifier_supply_num", &val) >= 0)
		desc->notifier_supply_num = val;
	else
		desc->notifier_supply_num = 0;

	if (of_property_read_u32(np, "tcpc,rp_level", &val) >= 0) {
		switch (val) {
		case TYPEC_RP_DFT:
		case TYPEC_RP_1_5:
		case TYPEC_RP_3_0:
			desc->rp_lvl = val;
			break;
		default:
			break;
		}
	}

#ifdef CONFIG_TCPC_VCONN_SUPPLY_MODE
	if (of_property_read_u32(np, "tcpc,vconn_supply", &val) >= 0) {
		if (val >= TCPC_VCONN_SUPPLY_NR)
			desc->vconn_supply = TCPC_VCONN_SUPPLY_ALWAYS;
		else
			desc->vconn_supply = val;
	} else {
		dev_info(dev, "use default VconnSupply\n");
		desc->vconn_supply = TCPC_VCONN_SUPPLY_ALWAYS;
	}
#endif	/* CONFIG_TCPC_VCONN_SUPPLY_MODE */

	if (of_property_read_string(np, "tcpc,name",
				(char const **)&name) < 0) {
		dev_info(dev, "use default name\n");
	}

	desc->name = devm_kstrdup(dev, name, GFP_KERNEL);
	if (!desc->name)
		return -ENOMEM;

	chip->tcpc_desc = desc;

	chip->tcpc = tcpc_device_register(dev,
			desc, &husb311_tcpc_ops, chip);
	if (IS_ERR_OR_NULL(chip->tcpc))
		return PTR_ERR(chip->tcpc) ?: -ENODEV;

#ifdef CONFIG_USB_PD_DISABLE_PE
	chip->tcpc->disable_pe = true;
#endif
	/* K310: match stock 08a04604 flags 0x808 (+0x91 for chip_id 0), no ALERT_V10 */
	chip->tcpc->tcpc_flags = TCPC_FLAGS_LPM_WAKEUP_WATCHDOG |
		TCPC_FLAGS_VCONN_SAFE5V_ONLY;
	if (!chip->chip_id)
		chip->tcpc->tcpc_flags |= TCPC_FLAGS_CHECK_RA_DETACHE |
			TCPC_FLAGS_RETRY_CRC_DISCARD | TCPC_FLAGS_PD_REV30;
	return 0;
}

static int husb311h_check_revision(struct i2c_client *client)
{
	u8 data = 1;
	int ret;

	ret = p10_husb_identity(client);
	if (ret)
		return ret;
	ret = husb311_write_device(client, HUSB311H_REG_SWRESET, 1, &data);
	if (ret < 0)
		return ret;
	usleep_range(1000, 2000);
	return p10_husb_word(client, 0x04);
}

static void husb311_stop_irq(struct husb311_chip *chip)
{
	husb311_release_irq(chip);
}


static ssize_t p0_tcpc_show(struct device *dev,
			    struct device_attribute *attr, char *buf)
{
	struct husb311_chip *chip = dev_get_drvdata(dev);
	struct i2c_client *client;
	int len = 0, i, ret;
	u8 b[2], st[6], v;
	static const u8 words[] = { 0x00, 0x02, 0x04, 0x06, 0x08, 0x0a, 0xa3 };
	static const u8 regs[] = { 0x90, 0x93, 0x95, 0x97, 0x99, 0x9b,
		0x9d, 0x9e, 0xa1, 0xa2, 0xaf };

	if (!chip || !chip->client)
		return -ENODEV;
	client = chip->client;
	len += scnprintf(buf + len, PAGE_SIZE - len,
		"K166 p0_tcpc direct i2c read-only\n");
	for (i = 0; i < ARRAY_SIZE(words); i++) {
		ret = husb311_read_device(client, words[i], 2, b);
		if (ret < 0)
			len += scnprintf(buf + len, PAGE_SIZE - len,
				"w%02x=ERR(%d)\n", words[i], ret);
		else
			len += scnprintf(buf + len, PAGE_SIZE - len,
				"w%02x=%02x%02x\n", words[i], b[1], b[0]);
	}
	for (i = 0; i < ARRAY_SIZE(regs); i++) {
		ret = husb311_read_device(client, regs[i], 1, &v);
		if (ret < 0)
			len += scnprintf(buf + len, PAGE_SIZE - len,
				"r%02x=ERR(%d)\n", regs[i], ret);
		else
			len += scnprintf(buf + len, PAGE_SIZE - len,
				"r%02x=%02x\n", regs[i], v);
	}
	ret = 0;
	for (i = 0; i < 6; i++) {
		int r = husb311_read_device(client, 0x19 + i, 1, &st[i]);
		if (r < 0) {
			ret = r;
			break;
		}
	}
	if (ret < 0) {
		len += scnprintf(buf + len, PAGE_SIZE - len,
			"core=ERR(%d)\n", ret);
		return len;
	}
	len += scnprintf(buf + len, PAGE_SIZE - len,
		"core tcpc_ctrl=%02x role_ctrl=%02x fault_ctrl=%02x power_ctrl=%02x cc_status=%02x power_status=%02x\n",
		st[0], st[1], st[2], st[3], st[4], st[5]);
	len += scnprintf(buf + len, PAGE_SIZE - len,
		"decoded polarity=%d role_drp=%d role_rp=%d role_cc2=%d role_cc1=%d vconn_ctrl=%d toggling=%d drp_result=%d cc2=%d cc1=%d vbus_pres_det=%d vbus_pres=%d vconn_pres=%d sink_vbus=%d\n",
		st[0] & 1, (st[1] >> 6) & 1, (st[1] >> 4) & 3,
		(st[1] >> 2) & 3, st[1] & 3, st[3] & 1,
		(st[4] >> 5) & 1, (st[4] >> 4) & 1,
		(st[4] >> 2) & 3, st[4] & 3,
		(st[5] >> 3) & 1, (st[5] >> 2) & 1,
		(st[5] >> 1) & 1, st[5] & 1);
	return len;
}
static DEVICE_ATTR_RO(p0_tcpc);

static int husb311_i2c_probe(struct i2c_client *client,
				const struct i2c_device_id *id)
{
	struct husb311_chip *chip;
	int ret = 0, chip_id;
	int gpio = p10_husb_gpio(client);

	if (gpio < 0)
		return gpio;
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_I2C_BLOCK))
		return -EOPNOTSUPP;

	chip_id = husb311h_check_revision(client);
	if (chip_id < 0)
		return chip_id;

#if TCPC_ENABLE_ANYMSG
	check_printk_performance();
#endif /* TCPC_ENABLE_ANYMSG */

	chip = devm_kzalloc(&client->dev, sizeof(*chip), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;

	chip->irq_gpio = gpio;
	chip->dev = &client->dev;
	chip->client = client;
	sema_init(&chip->io_lock, 1);
	sema_init(&chip->suspend_lock, 1);
	i2c_set_clientdata(client, chip);
	INIT_DELAYED_WORK(&chip->poll_work, husb311_poll_work);
	chip->irq_wake_lock =
		wakeup_source_register(chip->dev, "husb311h_irq_wake_lock");
	if (!chip->irq_wake_lock)
		return -ENOMEM;
	chip->chip_id = chip_id;
	dev_info(chip->dev, "vid=0x%04x pid=0x%04x did=0x%04x\n",
		 P10_HUSB_VID, P10_HUSB_PID, chip_id);

	ret = husb311_regmap_init(chip);
	if (ret < 0) {
		dev_err(chip->dev, "husb311 regmap init fail\n");
		goto err_regmap_init;
	}

	ret = husb311_tcpcdev_init(chip, &client->dev);
	if (ret < 0) {
		dev_err(&client->dev, "husb311 tcpc dev init fail\n");
		goto err_tcpc_reg;
	}

	ret = husb311_init_alert(chip->tcpc);
	if (ret < 0) {
		pr_err("husb311 init alert fail\n");
		goto err_irq_init;
	}

	ret = tcpc_schedule_init_work(chip->tcpc);
	if (ret < 0) {
		husb311_stop_irq(chip);
		goto err_irq_init;
	}
	if (device_create_file(&client->dev, &dev_attr_p0_tcpc))
		dev_warn(&client->dev, "K166 p0_tcpc create failed\n");
	else
		pr_info("K166 p0_tcpc sysfs ready\n");
	pr_info("%s probe OK!\n", __func__);
	return 0;

err_irq_init:
	tcpc_device_unregister(chip->dev, chip->tcpc);
err_tcpc_reg:
	husb311_regmap_deinit(chip);
err_regmap_init:
	wakeup_source_unregister(chip->irq_wake_lock);
	return ret;
}

static int husb311_i2c_remove(struct i2c_client *client)
{
	struct husb311_chip *chip = i2c_get_clientdata(client);

	device_remove_file(&client->dev, &dev_attr_p0_tcpc);
	if (chip) {
		husb311_stop_irq(chip);

		tcpc_device_unregister(chip->dev, chip->tcpc);
		husb311_regmap_deinit(chip);
		wakeup_source_unregister(chip->irq_wake_lock);
	}

	return 0;
}

#ifdef CONFIG_PM
static int husb311_i2c_suspend(struct device *dev)
{
	struct husb311_chip *chip;
	struct i2c_client *client = to_i2c_client(dev);

	if (client) {
		chip = i2c_get_clientdata(client);
		if (chip)
			down(&chip->suspend_lock);
	}

	return 0;
}

static int husb311_i2c_resume(struct device *dev)
{
	struct husb311_chip *chip;
	struct i2c_client *client = to_i2c_client(dev);

	if (client) {
		chip = i2c_get_clientdata(client);
		if (chip)
			up(&chip->suspend_lock);
	}

	return 0;
}

static void husb311_shutdown(struct i2c_client *client)
{
	struct husb311_chip *chip = i2c_get_clientdata(client);

	/* K260: fully release IRQ/wake/worker ownership before tcpm shutdown. */
	if (chip != NULL) {
		husb311_stop_irq(chip);
		if (chip->tcpc)
			tcpm_shutdown(chip->tcpc);
	}
}

#ifdef CONFIG_PM_RUNTIME
static int husb311_pm_suspend_runtime(struct device *device)
{
	dev_dbg(device, "pm_runtime: suspending...\n");
	return 0;
}

static int husb311_pm_resume_runtime(struct device *device)
{
	dev_dbg(device, "pm_runtime: resuming...\n");
	return 0;
}
#endif /* #ifdef CONFIG_PM_RUNTIME */

static const struct dev_pm_ops husb311_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(
			husb311_i2c_suspend,
			husb311_i2c_resume)
#ifdef CONFIG_PM_RUNTIME
	SET_RUNTIME_PM_OPS(
		husb311_pm_suspend_runtime,
		husb311_pm_resume_runtime,
		NULL
	)
#endif /* #ifdef CONFIG_PM_RUNTIME */
};
#define HUSB311_PM_OPS	(&husb311_pm_ops)
#else
#define HUSB311_PM_OPS	(NULL)
#endif /* CONFIG_PM */

static const struct i2c_device_id husb311_id_table[] = {
	{"husb311", 0},
	{},
};
MODULE_DEVICE_TABLE(i2c, husb311_id_table);

static const struct of_device_id rt_match_table[] = {
	{ .compatible = "hynetek,husb311" },
	{},
};

static struct i2c_driver husb311_driver = {
	.driver = {
		.name = "husb311",
		.suppress_bind_attrs = true,
		.owner = THIS_MODULE,
		.of_match_table = rt_match_table,
		.pm = HUSB311_PM_OPS,
	},
	.probe = husb311_i2c_probe,
	.remove = husb311_i2c_remove,
	.shutdown = husb311_shutdown,
	.id_table = husb311_id_table,
};

static int __init husb311_init(void)
{
	return i2c_add_driver(&husb311_driver);
}
subsys_initcall(husb311_init);

static void __exit husb311_exit(void)
{
	i2c_del_driver(&husb311_driver);
}
module_exit(husb311_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Jeff Chang <jeff_chang@richtek.com>");
MODULE_DESCRIPTION("HUSB311 TCPC Driver");
MODULE_VERSION(HUSB311H_DRV_VERSION);
