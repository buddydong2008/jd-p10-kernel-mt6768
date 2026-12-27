// SPDX-License-Identifier: GPL-2.0
/* JD P10 STK3X3X, MTK polling path only. One board, one sensor. */
#include <linux/i2c.h>
#include <linux/of.h>
#include "inc/alsps.h"
#include "../jd_p10_sensor_io.h"

static DEFINE_MUTEX(stk_lock);
static struct i2c_client *stk;
static bool requested;
static bool sleeping;
static bool ready;
static int last;

static int stk_enable(int on)
{
	int ret = 0;

	mutex_lock(&stk_lock);
	if (!stk || !ready)
		ret = -ENODEV;
	else if (!sleeping && requested != !!on)
		ret = p10_als_power(stk, on);
	if (!ret) {
		/* Start each new request with an empty light filter. */
		if (on && !requested)
			last = 0;
		requested = !!on;
	}
	mutex_unlock(&stk_lock);
	return ret;
}

static int stk_sample(int *value, int *status)
{
	int ret = -EAGAIN;

	mutex_lock(&stk_lock);
	if (stk && ready && requested && !sleeping)
		ret = p10_light(stk, &last, value);
	if (!ret)
		*status = SENSOR_STATUS_ACCURACY_LOW;
	mutex_unlock(&stk_lock);
	return ret;
}

static int stk_batch(int flag, int64_t ns, int64_t latency)
{
	/*
	 * The vendor HAL can request 5 ms. After this callback succeeds,
	 * als_enable_and_batch() floors the polling interval at 10 ms.
	 */
	return ns >= 5000000 && ns <= 10000000000LL && !latency ? 0 : -EINVAL;
}

static int stk_probe(struct i2c_client *c, const struct i2c_device_id *id)
{
	struct i2c_client *target;
	int ret = -EBUSY;

	if (c->adapter->nr != 1 || c->flags ||
	    !of_device_is_compatible(c->dev.of_node, "mediatek,alsps") ||
	    !i2c_check_functionality(c->adapter, I2C_FUNC_I2C))
		return -ENODEV;

	mutex_lock(&stk_lock);
	if (stk)
		goto out;
	target = c->addr == 0x57 ? c : i2c_new_dummy(c->adapter, 0x57);
	if (!target)
		goto out;
	ret = p10_match_stk(target);
	if (!ret) {
		stk = target;
		last = 0;
		ready = true;
		sleeping = false;
		requested = false;
		dev_info(&c->dev, "JD_STK addr=57 pid=5b vid=00 idle\n");
	} else if (target != c) {
		i2c_unregister_device(target);
	}
out:
	mutex_unlock(&stk_lock);
	if (ret)
		dev_warn(&c->dev, "JD_STK probe failed %d\n", ret);
	return ret;
}

static int stk_remove(struct i2c_client *c)
{
	mutex_lock(&stk_lock);
	if (stk && ready && requested && !sleeping)
		p10_als_power(stk, false);
	if (stk && stk != c)
		i2c_unregister_device(stk);
	stk = NULL;
	ready = false;
	mutex_unlock(&stk_lock);
	return 0;
}

static int __maybe_unused stk_suspend(struct device *dev)
{
	int ret = 0;

	mutex_lock(&stk_lock);
	if (ready && requested)
		ret = p10_als_power(stk, false);
	if (!ret)
		sleeping = true;
	mutex_unlock(&stk_lock);
	return ret;
}

static int __maybe_unused stk_resume(struct device *dev)
{
	int ret;

	mutex_lock(&stk_lock);
	ret = requested ? p10_als_power(stk, true) : p10_match_stk(stk);
	ready = !ret;
	sleeping = false;
	mutex_unlock(&stk_lock);
	return ret;
}

static SIMPLE_DEV_PM_OPS(stk_pm, stk_suspend, stk_resume);

static const struct of_device_id stk_of[] = {
	{ .compatible = "mediatek,alsps" }, {}
};
static const struct i2c_device_id stk_ids[] = {
	{ "jd_p10_stk_als", 0 }, {}
};
static struct i2c_driver stk_driver = {
	.driver = {
		.name = "jd_p10_stk_als",
		.of_match_table = stk_of,
		.pm = &stk_pm,
	},
	.probe = stk_probe,
	.remove = stk_remove,
	.id_table = stk_ids,
};

static int stk_start(void)
{
	struct als_data_path data = {
		.get_data = stk_sample,
		.vender_div = 100,
	};
	struct als_control_path ctl = {
		.enable_nodata = stk_enable,
		.batch = stk_batch,
		.flush = als_flush_report,
	};
	int ret = i2c_add_driver(&stk_driver);

	if (ret)
		return ret;
	mutex_lock(&stk_lock);
	ret = ready ? 0 : -ENODEV;
	mutex_unlock(&stk_lock);
	if (!ret)
		ret = als_register_data_path(&data);
	if (!ret)
		ret = als_register_control_path(&ctl);
	if (ret)
		i2c_del_driver(&stk_driver);
	else
		pr_info("JD_STK MTK polling registered\n");
	return ret;
}

static int stk_stop(void)
{
	i2c_del_driver(&stk_driver);
	return 0;
}

static struct alsps_init_info stk_info = {
	.name = "jd_p10_stk_als",
	.init = stk_start,
	.uninit = stk_stop,
};

static int __init stk_init(void)
{
	return alsps_driver_add(&stk_info);
}
module_init(stk_init);
