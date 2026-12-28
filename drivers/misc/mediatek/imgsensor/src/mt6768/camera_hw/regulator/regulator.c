/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include "regulator.h"
#include "../../../../../include/mt-plat/upmu_common.h"


#include <mt-plat/aee.h>
#include <asm/siginfo.h>

#include <linux/rcupdate.h>
#include <linux/sched.h>
#include <linux/notifier.h>
#include <linux/regulator/consumer.h>
#include <linux/sched/signal.h>

static struct REGULATOR *preg_own;
static bool Is_Notify_call[IMGSENSOR_SENSOR_IDX_MAX_NUM][REGULATOR_TYPE_MAX_NUM];

struct reg_oc_debug_t {
	const char *name;
	struct notifier_block nb;
	struct regulator *regulator;
	struct work_struct work;
	unsigned int times;
	unsigned int md_reg_idx;
	bool is_md_reg;
};

static struct reg_oc_debug_t
	reg_oc_debug[IMGSENSOR_SENSOR_IDX_MAX_NUM][REGULATOR_TYPE_MAX_NUM];

static const int regulator_voltage[] = {
	REGULATOR_VOLTAGE_0,
	REGULATOR_VOLTAGE_1000,
	REGULATOR_VOLTAGE_1100,
	REGULATOR_VOLTAGE_1200,
	REGULATOR_VOLTAGE_1210,
	REGULATOR_VOLTAGE_1220,
	REGULATOR_VOLTAGE_1500,
	REGULATOR_VOLTAGE_1800,
	REGULATOR_VOLTAGE_2500,
	REGULATOR_VOLTAGE_2800,
	REGULATOR_VOLTAGE_2900,
};

struct REGULATOR_CTRL regulator_control[REGULATOR_TYPE_MAX_NUM] = {
	{"vcama"},
	{"vcamd"},
	{"vcamio"},
};

static struct REGULATOR reg_instance;

#ifdef CONFIG_JD_P10_CAMERA_GC5035SUB
/* The regulator chain is blocking. Its callback must not take oc_mutex,
 * which is held while unregistering and waiting for callbacks to finish.
 */
static DEFINE_MUTEX(jd_p10_owner_lock);
static struct pid *jd_p10_owner;

static void jd_p10_set_owner(struct pid *next)
{
	struct pid *old;

	/* Transfer the caller's reference and retire the previous session. */
	mutex_lock(&jd_p10_owner_lock);
	old = jd_p10_owner;
	jd_p10_owner = next;
	reg_instance.pid = next ? pid_nr(next) : -1;
	mutex_unlock(&jd_p10_owner_lock);
	if (old)
		put_pid(old);
}

static struct pid *jd_p10_get_owner(void)
{
	struct pid *owner;

	mutex_lock(&jd_p10_owner_lock);
	owner = get_pid(jd_p10_owner);
	mutex_unlock(&jd_p10_owner_lock);
	return owner;
}
#endif

static int regulator_oc_notify(
	struct notifier_block *nb, unsigned long event, void *data)
{
#ifdef CONFIG_JD_P10_CAMERA_GC5035SUB
	struct reg_oc_debug_t *entry = container_of(nb, struct reg_oc_debug_t, nb);
	struct pid *owner;

	if (event != REGULATOR_EVENT_OVER_CURRENT)
		return NOTIFY_OK;

	owner = jd_p10_get_owner();
	pr_info("Imgsensor OC notify regulator: %s OC pid %ld\n",
		entry->name, owner ? (long)pid_nr(owner) : -1L);
	gimgsensor.status.oc = 1;
	aee_kernel_warning("Imgsensor OC", "Over current");
	if (owner) {
		/* Preserve the original receiver across exit and numeric PID reuse. */
		kill_pid(owner, SIGKILL, 1);
		put_pid(owner);
	}
	return NOTIFY_OK;
#else
		struct reg_oc_debug_t *reg_oc_dbg =
			container_of(nb, struct reg_oc_debug_t, nb);

		if (event != REGULATOR_EVENT_OVER_CURRENT)
			return NOTIFY_OK;

		/* Do OC handling */
		pr_info("Imgsensor OC notify regulator: %s OC pid %ld\n",
			reg_oc_dbg->name, (long)reg_instance.pid);

		gimgsensor.status.oc = 1;
		aee_kernel_warning("Imgsensor OC", "Over current");
		if (reg_instance.pid != -1 &&
		pid_task(find_get_pid(reg_instance.pid), PIDTYPE_PID) != NULL) {
			force_sig(SIGKILL,
				pid_task(find_get_pid(reg_instance.pid),
				PIDTYPE_PID));
		}
		return NOTIFY_OK;
#endif
}

#define OC_MODULE "camera"
enum IMGSENSOR_RETURN imgsensor_oc_interrupt(
	enum IMGSENSOR_SENSOR_IDX sensor_idx, bool enable)
{
#ifdef CONFIG_JD_P10_CAMERA_GC5035SUB
	/* Only the SUB sensor can own an OC registration in this build. */
	enum IMGSENSOR_RETURN result = IMGSENSOR_RETURN_SUCCESS;
	struct reg_oc_debug_t *entry;
	struct regulator *rail;
	struct pid *owner;
	int i;

	if (sensor_idx != IMGSENSOR_SENSOR_IDX_SUB)
		return IMGSENSOR_RETURN_SUCCESS;

	mutex_lock(&oc_mutex);
	if (enable) {
		if (!preg_own || reg_instance.pid != -1) {
			result = IMGSENSOR_RETURN_ERROR;
			goto out;
		}
		mdelay(5);
		for (i = 0; i < REGULATOR_TYPE_MAX_NUM; i++) {
			/* DVDD is a GPIO here. Do not claim a shared rail. */
			if (i == REGULATOR_TYPE_VCAMD)
				continue;
			rail = preg_own->pregulator[sensor_idx][i];
			if (!rail || atomic_read(&preg_own->enable_cnt[sensor_idx][i]) <= 0 ||
			    regulator_is_enabled(rail) <= 0) {
				result = IMGSENSOR_RETURN_ERROR;
				goto detach;
			}
			entry = &reg_oc_debug[sensor_idx][i];
			entry->name = regulator_control[i].pregulator_type;
			entry->regulator = rail;
			entry->nb.notifier_call = regulator_oc_notify;
			if (devm_regulator_register_notifier(rail, &entry->nb)) {
				result = IMGSENSOR_RETURN_ERROR;
				goto detach;
			}
			Is_Notify_call[sensor_idx][i] = true;
		}
		owner = get_task_pid(current, PIDTYPE_TGID);
		if (!owner) {
			result = IMGSENSOR_RETURN_ERROR;
			goto detach;
		}
		jd_p10_set_owner(owner);
		goto out;
	}
detach:
	jd_p10_set_owner(NULL);
	for (i = REGULATOR_TYPE_MAX_NUM - 1; i >= 0; i--) {
		if (!Is_Notify_call[sensor_idx][i])
			continue;
		entry = &reg_oc_debug[sensor_idx][i];
		devm_regulator_unregister_notifier(entry->regulator, &entry->nb);
		Is_Notify_call[sensor_idx][i] = false;
	}
out:
	mutex_unlock(&oc_mutex);
	return result;
#else
	int i = 0;
	int ret = 0;

	mutex_lock(&oc_mutex);
	if (enable) {
		mdelay(5);
		for (i = 0; i < REGULATOR_TYPE_MAX_NUM; i++) {
			if (preg_own->pregulator[(unsigned int)sensor_idx][i] &&
			regulator_is_enabled(preg_own->pregulator[(unsigned int)sensor_idx][i]) &&
			!Is_Notify_call[(unsigned int)sensor_idx][i]
			) {
				/* oc notifier callback function */
			reg_oc_debug[(unsigned int)sensor_idx][i].name =
					regulator_control[i].pregulator_type;
				reg_oc_debug[(unsigned int)sensor_idx][i].regulator =
					preg_own->pregulator[(unsigned int)sensor_idx][i];
				reg_oc_debug[(unsigned int)sensor_idx][i].nb.notifier_call =
					regulator_oc_notify;
				ret = devm_regulator_register_notifier(
					preg_own->pregulator[(unsigned int)sensor_idx][i],
					&reg_oc_debug[(unsigned int)sensor_idx][i].nb);
				Is_Notify_call[(unsigned int)sensor_idx][i] = true;

				if (ret) {
					pr_info(
					"regulator notifier request error\n");
				}
				pr_debug(
					"[regulator] %s idx=%d %s enable=%d oc enabled\n",
					__func__,
					sensor_idx,
					regulator_control[i].pregulator_type,
					enable);
			}
		}
		rcu_read_lock();
		reg_instance.pid = current->tgid;
		rcu_read_unlock();
	} else {
		reg_instance.pid = -1;
		/* Disable interrupt before power off */

		for (i = 0; i < REGULATOR_TYPE_MAX_NUM; i++) {
			if (preg_own->pregulator[(unsigned int)sensor_idx][i] &&
			regulator_is_enabled(preg_own->pregulator[(unsigned int)sensor_idx][i]) &&
			Is_Notify_call[(unsigned int)sensor_idx][i]
			) {
				/* oc notifier callback function */
				devm_regulator_unregister_notifier(
					preg_own->pregulator[(unsigned int)sensor_idx][i],
					&reg_oc_debug[(unsigned int)sensor_idx][i].nb);
				Is_Notify_call[(unsigned int)sensor_idx][i] = false;
				pr_info("Unregister OC notifier");
			}
		}

	}
	mutex_unlock(&oc_mutex);
	return IMGSENSOR_RETURN_SUCCESS;
#endif
}

enum IMGSENSOR_RETURN imgsensor_oc_init(void)
{
	/* Register your interrupt handler of OC interrupt at first */

	gimgsensor.status.oc  = 0;
	gimgsensor.imgsensor_oc_irq_enable = imgsensor_oc_interrupt;
	reg_instance.pid = -1;

	return IMGSENSOR_RETURN_SUCCESS;
}

static enum IMGSENSOR_RETURN regulator_init(void *pinstance)
{
	struct REGULATOR *preg = (struct REGULATOR *)pinstance;
	struct device            *pdevice;
	struct device_node       *pof_node;
	int j, i;
	char str_regulator_name[LENGTH_FOR_SNPRINTF];

	pdevice  = gimgsensor_device;
	pof_node = pdevice->of_node;
	pdevice->of_node =
		of_find_compatible_node(NULL, NULL, "mediatek,camera_hw");

	if (pdevice->of_node == NULL) {
		pr_debug("regulator get cust camera node failed!\n");
		pdevice->of_node = pof_node;
		return IMGSENSOR_RETURN_ERROR;
	}

	for (j = IMGSENSOR_SENSOR_IDX_MIN_NUM;
		j < IMGSENSOR_SENSOR_IDX_MAX_NUM;
		j++) {
		for (i = 0; i < REGULATOR_TYPE_MAX_NUM; i++) {
			snprintf(str_regulator_name,
					sizeof(str_regulator_name),
					"cam%d_%s",
					j,
					regulator_control[i].pregulator_type);
			preg->pregulator[j][i] =
			    regulator_get_optional(
				pdevice, str_regulator_name);
			if (IS_ERR(preg->pregulator[j][i]))
				preg->pregulator[j][i] = NULL;
			if (preg->pregulator[j][i] == NULL)
				pr_debug("regulator[%d][%d]  %s fail!\n",
					j, i, str_regulator_name);

			atomic_set(&preg->enable_cnt[j][i], 0);
		}
	}
	pdevice->of_node = pof_node;
	imgsensor_oc_init();
	preg_own = (struct REGULATOR *)pinstance;
	return IMGSENSOR_RETURN_SUCCESS;
}
static enum IMGSENSOR_RETURN regulator_release(void *pinstance)
{
	struct REGULATOR *preg = (struct REGULATOR *)pinstance;
	int type, idx;
	struct regulator *pregulator = NULL;
	atomic_t *enable_cnt = NULL;

	for (idx = IMGSENSOR_SENSOR_IDX_MIN_NUM;
		idx < IMGSENSOR_SENSOR_IDX_MAX_NUM;
		idx++) {

		for (type = 0; type < REGULATOR_TYPE_MAX_NUM; type++) {
			pregulator = preg->pregulator[idx][type];
			enable_cnt = &preg->enable_cnt[idx][type];
			if (pregulator != NULL) {
				for (; atomic_read(enable_cnt) > 0; ) {
					regulator_disable(pregulator);
					atomic_dec(enable_cnt);
				}
			}
		}
	}
	return IMGSENSOR_RETURN_SUCCESS;
}

static enum IMGSENSOR_RETURN regulator_set(
	void *pinstance,
	enum IMGSENSOR_SENSOR_IDX   sensor_idx,
	enum IMGSENSOR_HW_PIN       pin,
	enum IMGSENSOR_HW_PIN_STATE pin_state)
{
	struct regulator     *pregulator;
	struct REGULATOR     *preg = (struct REGULATOR *)pinstance;
	int reg_type_offset;
	atomic_t	*enable_cnt;

	if (pin > IMGSENSOR_HW_PIN_DOVDD   ||
	    pin < IMGSENSOR_HW_PIN_AVDD    ||
	    pin_state < IMGSENSOR_HW_PIN_STATE_LEVEL_0 ||
	    pin_state >= IMGSENSOR_HW_PIN_STATE_LEVEL_HIGH)
		return IMGSENSOR_RETURN_ERROR;

	reg_type_offset = REGULATOR_TYPE_VCAMA;

	pregulator =
		preg->pregulator[(unsigned int)sensor_idx][
			reg_type_offset + pin - IMGSENSOR_HW_PIN_AVDD];

	enable_cnt =
		&preg->enable_cnt[(unsigned int)sensor_idx][
			reg_type_offset + pin - IMGSENSOR_HW_PIN_AVDD];

#ifdef CONFIG_JD_P10_CAMERA_GC5035SUB
	if (!pregulator)
		return IMGSENSOR_RETURN_ERROR;
	if (pin_state == IMGSENSOR_HW_PIN_STATE_LEVEL_0) {
		/* Pair only enables owned by this sensor. */
		if (atomic_read(enable_cnt) <= 0 || regulator_disable(pregulator))
			return IMGSENSOR_RETURN_ERROR;
		atomic_dec(enable_cnt);
		return IMGSENSOR_RETURN_SUCCESS;
	}
#endif
	if (pregulator) {
		if (pin_state != IMGSENSOR_HW_PIN_STATE_LEVEL_0) {

			if (regulator_set_voltage(
				pregulator,
				regulator_voltage[
				    pin_state - IMGSENSOR_HW_PIN_STATE_LEVEL_0],
				regulator_voltage[
				 pin_state - IMGSENSOR_HW_PIN_STATE_LEVEL_0])) {

				pr_err(
				    "[regulator]fail to regulator_set_voltage, powertype:%d powerId:%d\n",
				    pin,
				    regulator_voltage[
				   pin_state - IMGSENSOR_HW_PIN_STATE_LEVEL_0]);
#ifdef CONFIG_JD_P10_CAMERA_GC5035SUB
				return IMGSENSOR_RETURN_ERROR;
#endif
			}
			if (regulator_enable(pregulator)) {
				pr_err(
				    "[regulator]fail to regulator_enable, powertype:%d powerId:%d\n",
				    pin,
				    regulator_voltage[
				   pin_state - IMGSENSOR_HW_PIN_STATE_LEVEL_0]);

				return IMGSENSOR_RETURN_ERROR;
			}
			atomic_inc(enable_cnt);
		} else {
			if (regulator_is_enabled(pregulator)) {
				/*pr_debug("[regulator]%d is enabled\n", pin);*/

				if (regulator_disable(pregulator)) {
					pr_err(
					    "[regulator]fail to regulator_disable, powertype: %d\n",
					    pin);
					return IMGSENSOR_RETURN_ERROR;
				}
			}
			atomic_dec(enable_cnt);
		}
	} else {
		pr_err("regulator == NULL %d %d %d\n",
		    reg_type_offset,
		    pin,
		    IMGSENSOR_HW_PIN_AVDD);
	}

	return IMGSENSOR_RETURN_SUCCESS;
}

static struct IMGSENSOR_HW_DEVICE device = {
	.pinstance = (void *)&reg_instance,
	.init      = regulator_init,
	.set       = regulator_set,
	.release   = regulator_release,
	.id        = IMGSENSOR_HW_ID_REGULATOR
};

enum IMGSENSOR_RETURN imgsensor_hw_regulator_open(
	struct IMGSENSOR_HW_DEVICE **pdevice)
{
	*pdevice = &device;
	return IMGSENSOR_RETURN_SUCCESS;
}

