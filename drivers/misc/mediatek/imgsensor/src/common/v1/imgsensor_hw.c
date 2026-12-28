// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include "imgsensor_sensor.h"

#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/string.h>

#include "../../../inc/kd_camera_typedef.h"
#include "../../../inc/kd_camera_feature.h"
#ifdef CONFIG_JD_P10_CAMERA_GC5035SUB
#include "../../../inc/kd_imgsensor.h"
#include <linux/mutex.h>
#endif


#include "imgsensor_hw.h"

#ifdef CONFIG_JD_P10_CAMERA_GC5035SUB
/* The secondary camera is the only registered sensor in this build.
 * Track completed operations separately, including the two PDN and RST
 * levels. A failed disable can then be retried without a second disable
 * of a different consumer.
 */
static DEFINE_MUTEX(jd_p10_sub_lock);

static enum IMGSENSOR_RETURN jd_p10_sub_set(struct IMGSENSOR_HW *hw,
		struct IMGSENSOR_HW_POWER_INFO *info, bool on)
{
	const enum IMGSENSOR_SENSOR_IDX slot = IMGSENSOR_SENSOR_IDX_SUB;
	enum IMGSENSOR_HW_ID id;
	struct IMGSENSOR_HW_DEVICE *dev;

	if (info->pin <= IMGSENSOR_HW_PIN_NONE ||
	    info->pin >= IMGSENSOR_HW_PIN_MAX_NUM)
		return IMGSENSOR_RETURN_ERROR;
	id = hw->sensor_pwr[slot].id[info->pin];
	if ((unsigned int)id >= IMGSENSOR_HW_ID_MAX_NUM)
		return IMGSENSOR_RETURN_ERROR;
	dev = hw->pdev[id];
	if (!dev || !dev->set)
		return IMGSENSOR_RETURN_ERROR;
	return dev->set(dev->pinstance, slot, info->pin,
			on ? info->pin_state_on : info->pin_state_off);
}

static enum IMGSENSOR_RETURN jd_p10_sub_power(struct IMGSENSOR_HW *hw,
		enum IMGSENSOR_HW_POWER_STATUS status)
{
	struct IMGSENSOR_HW_POWER_SEQ *seq = sensor_power_sequence;
	struct IMGSENSOR_HW_POWER_INFO *steps = seq->pwr_info;
	enum IMGSENSOR_RETURN ret = IMGSENSOR_RETURN_SUCCESS;
	int i;

	if (!seq->name || strcmp(seq->name, JD_P10_GC5035SUB_NAME) ||
	    steps[0].pin == IMGSENSOR_HW_PIN_NONE)
		return IMGSENSOR_RETURN_ERROR;

	mutex_lock(&jd_p10_sub_lock);
	if (status == IMGSENSOR_HW_POWER_STATUS_ON) {
		if (hw->jd_sub_pending) {
			ret = IMGSENSOR_RETURN_ERROR;
			goto out;
		}
		for (i = 0; i < IMGSENSOR_HW_POWER_INFO_MAX; i++) {
			if (steps[i].pin == IMGSENSOR_HW_PIN_NONE) {
				mdelay(5);
				goto out;
			}
			if (jd_p10_sub_set(hw, &steps[i], true) !=
			    IMGSENSOR_RETURN_SUCCESS)
				break;
			hw->jd_sub_pending |= 1U << i;
			mdelay(steps[i].pin_on_delay);
		}
		/* Abort before the first sensor transfer. */
		ret = IMGSENSOR_RETURN_ERROR;
	}
	for (i = IMGSENSOR_HW_POWER_INFO_MAX - 1; i >= 0; i--) {
		if (!(hw->jd_sub_pending & (1U << i)))
			continue;
		mdelay(steps[i].pin_on_delay);
		if (jd_p10_sub_set(hw, &steps[i], false) !=
		    IMGSENSOR_RETURN_SUCCESS)
			ret = IMGSENSOR_RETURN_ERROR;
		else
			hw->jd_sub_pending &= ~(1U << i);
	}
out:
	mutex_unlock(&jd_p10_sub_lock);
	return ret;
}
#endif

enum IMGSENSOR_RETURN imgsensor_hw_release_all(struct IMGSENSOR_HW *phw)
{
#ifdef CONFIG_JD_P10_CAMERA_GC5035SUB
	return jd_p10_sub_power(phw, IMGSENSOR_HW_POWER_STATUS_OFF);
#else
	int i;

	for (i = 0; i < IMGSENSOR_HW_ID_MAX_NUM; i++) {
		if (phw->pdev[i]->release != NULL)
			(phw->pdev[i]->release)(phw->pdev[i]->pinstance);
	}
	return IMGSENSOR_RETURN_SUCCESS;
#endif
}
enum IMGSENSOR_RETURN imgsensor_hw_init(struct IMGSENSOR_HW *phw)
{
	struct IMGSENSOR_HW_SENSOR_POWER      *psensor_pwr;
	struct IMGSENSOR_HW_CFG               *pcust_pwr_cfg;
	struct IMGSENSOR_HW_CUSTOM_POWER_INFO *ppwr_info;
	int i, j;
	char str_prop_name[LENGTH_FOR_SNPRINTF];
	struct device_node *of_node
		= of_find_compatible_node(NULL, NULL, "mediatek,camera_hw");

	for (i = 0; i < IMGSENSOR_HW_ID_MAX_NUM; i++) {
		if (hw_open[i] != NULL)
			(hw_open[i])(&phw->pdev[i]);

		if (phw->pdev[i]->init != NULL)
			(phw->pdev[i]->init)(phw->pdev[i]->pinstance);
	}

	for (i = 0; i < IMGSENSOR_SENSOR_IDX_MAX_NUM; i++) {
		psensor_pwr = &phw->sensor_pwr[i];

		pcust_pwr_cfg = imgsensor_custom_config;
		while (pcust_pwr_cfg->sensor_idx != i &&
		       pcust_pwr_cfg->sensor_idx != IMGSENSOR_SENSOR_IDX_NONE)
			pcust_pwr_cfg++;

		if (pcust_pwr_cfg->sensor_idx == IMGSENSOR_SENSOR_IDX_NONE)
			continue;

		ppwr_info = pcust_pwr_cfg->pwr_info;
		while (ppwr_info->pin != IMGSENSOR_HW_PIN_NONE) {
			for (j = 0; j < IMGSENSOR_HW_ID_MAX_NUM; j++)
				if (ppwr_info->id == phw->pdev[j]->id)
					break;

			psensor_pwr->id[ppwr_info->pin] = j;
			ppwr_info++;
		}
	}

	for (i = 0; i < IMGSENSOR_SENSOR_IDX_MAX_NUM; i++) {
		memset(str_prop_name, 0, sizeof(str_prop_name));
		snprintf(str_prop_name,
					sizeof(str_prop_name),
					"cam%d_%s",
					i,
					"enable_sensor");
		if (of_property_read_string(
			of_node,
			str_prop_name,
			&phw->enable_sensor_by_index[i]) < 0) {
			pr_info("Property cust-sensor not defined\n");
			phw->enable_sensor_by_index[i] = NULL;
		}
	}
	return IMGSENSOR_RETURN_SUCCESS;
}

#ifndef CONFIG_JD_P10_CAMERA_GC5035SUB
static enum IMGSENSOR_RETURN imgsensor_hw_power_sequence(
	struct IMGSENSOR_HW             *phw,
	enum   IMGSENSOR_SENSOR_IDX      sensor_idx,
	enum   IMGSENSOR_HW_POWER_STATUS pwr_status,
	struct IMGSENSOR_HW_POWER_SEQ   *ppower_sequence,
	char *pcurr_idx)
{
	struct IMGSENSOR_HW_SENSOR_POWER *psensor_pwr =
	    &phw->sensor_pwr[sensor_idx];

	struct IMGSENSOR_HW_POWER_SEQ    *ppwr_seq = ppower_sequence;
	struct IMGSENSOR_HW_POWER_INFO   *ppwr_info;
	struct IMGSENSOR_HW_DEVICE       *pdev;
	int                               pin_cnt = 0;

	while (ppwr_seq < ppower_sequence + IMGSENSOR_HW_SENSOR_MAX_NUM &&
		ppwr_seq->name != NULL) {
		if (!strcmp(ppwr_seq->name, PLATFORM_POWER_SEQ_NAME)) {
			if (sensor_idx == ppwr_seq->_idx)
				break;
		} else {
			if (!strcmp(ppwr_seq->name, pcurr_idx))
				break;
		}
		ppwr_seq++;
	}

	if (ppwr_seq->name == NULL)
		return IMGSENSOR_RETURN_ERROR;

	ppwr_info = ppwr_seq->pwr_info;

	while (ppwr_info->pin != IMGSENSOR_HW_PIN_NONE &&
		ppwr_info < ppwr_seq->pwr_info + IMGSENSOR_HW_POWER_INFO_MAX) {

		if (pwr_status == IMGSENSOR_HW_POWER_STATUS_ON &&
		   ppwr_info->pin != IMGSENSOR_HW_PIN_UNDEF) {
			pdev = phw->pdev[psensor_pwr->id[ppwr_info->pin]];
		/*pr_debug(
		 *  "sensor_idx = %d, pin=%d, pin_state_on=%d, hw_id =%d\n",
		 *  sensor_idx,
		 *  ppwr_info->pin,
		 *  ppwr_info->pin_state_on,
		 * psensor_pwr->id[ppwr_info->pin]);
		 */

			if (pdev->set != NULL)
				pdev->set(
				    pdev->pinstance,
				    sensor_idx,
				    ppwr_info->pin,
				    ppwr_info->pin_state_on);

			mdelay(ppwr_info->pin_on_delay);
		}

		ppwr_info++;
		pin_cnt++;
	}

	if (pwr_status == IMGSENSOR_HW_POWER_STATUS_OFF) {
		while (pin_cnt) {
			ppwr_info--;
			pin_cnt--;

			if (ppwr_info->pin != IMGSENSOR_HW_PIN_UNDEF) {
				pdev =
				    phw->pdev[psensor_pwr->id[ppwr_info->pin]];
				mdelay(ppwr_info->pin_on_delay);

				if (pdev->set != NULL)
					pdev->set(
					    pdev->pinstance,
					    sensor_idx,
					    ppwr_info->pin,
					    ppwr_info->pin_state_off);
			}
		}
	}

	/* wait for power stable */
	if (pwr_status == IMGSENSOR_HW_POWER_STATUS_ON)
		mdelay(5);
	return IMGSENSOR_RETURN_SUCCESS;
}

#endif

enum IMGSENSOR_RETURN imgsensor_hw_power(
	struct IMGSENSOR_HW     *phw,
	struct IMGSENSOR_SENSOR *psensor,
	char *curr_sensor_name,
	enum IMGSENSOR_HW_POWER_STATUS pwr_status)
{
	enum IMGSENSOR_SENSOR_IDX sensor_idx = psensor->inst.sensor_idx;
#ifndef CONFIG_JD_P10_CAMERA_GC5035SUB
	char str_index[LENGTH_FOR_SNPRINTF];
	int ret = 0;
#else
	if (sensor_idx != IMGSENSOR_SENSOR_IDX_SUB ||
	    !curr_sensor_name ||
	    strcmp(curr_sensor_name, JD_P10_GC5035SUB_NAME))
		return IMGSENSOR_RETURN_ERROR;
#endif

	pr_info(
		"sensor_idx %d, power %d curr_sensor_name %s, enable list %s\n",
		sensor_idx,
		pwr_status,
		curr_sensor_name,
		phw->enable_sensor_by_index[(uint32_t)sensor_idx] == NULL
		? "NULL"
		: phw->enable_sensor_by_index[(uint32_t)sensor_idx]);

	if (phw->enable_sensor_by_index[(uint32_t)sensor_idx] &&
	!strstr(phw->enable_sensor_by_index[(uint32_t)sensor_idx], curr_sensor_name))
		return IMGSENSOR_RETURN_ERROR;


#ifdef CONFIG_JD_P10_CAMERA_GC5035SUB
	return jd_p10_sub_power(phw, pwr_status);
#else
	ret = snprintf(str_index, sizeof(str_index), "%d", sensor_idx);
	if (ret == 0) {
		pr_info("Error! snprintf allocate 0");
		ret = IMGSENSOR_RETURN_ERROR;
		return ret;
	}
	imgsensor_hw_power_sequence(
	    phw,
	    sensor_idx,
	    pwr_status,
	    platform_power_sequence,
	    str_index);

	imgsensor_hw_power_sequence(
	    phw,
	    sensor_idx,
	    pwr_status,
	    sensor_power_sequence,
	    curr_sensor_name);

	return IMGSENSOR_RETURN_SUCCESS;
#endif
}
