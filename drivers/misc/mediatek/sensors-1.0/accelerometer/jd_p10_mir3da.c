// SPDX-License-Identifier: GPL-2.0
/* JD P10 MIR3DA, MTK polling path only. One board, one sensor. */
#include <linux/i2c.h>
#include <linux/of.h>
#include "inc/accel.h"
#include "../jd_p10_sensor_io.h"
#ifdef CONFIG_JD_P10_MIR3DA_STOCK_FILTER
#include "jd_p10_mira_filter.h"
#endif

static DEFINE_MUTEX(mira_lock);
static struct i2c_client *mira;
static bool requested;
static bool sleeping;
static bool ready;
#ifdef CONFIG_JD_P10_MIR3DA_STOCK_FILTER
static struct p10_mira_filter mira_filter;
#endif

static int mira_configure(struct i2c_client *c)
{
	int ret = p10_configure(c, true);

#ifdef CONFIG_JD_P10_MIR3DA_STOCK_FILTER
	if (!ret && mira_filter.mode == P10_MIRA_UNKNOWN)
		mira_filter.mode = p10_mira_select(c);
#endif
	return ret;
}

static int mira_enable(int on)
{
	int ret = 0;

	mutex_lock(&mira_lock);
	if (!mira || !ready)
		ret = -ENODEV;
	else if (!sleeping && requested != !!on)
		ret = on ? mira_configure(mira) : p10_power(mira, false);
	if (!ret)
		requested = !!on;
	mutex_unlock(&mira_lock);
	return ret;
}

static int mira_read(int *x, int *y, int *z, int *status)
{
	int ret;

#ifdef CONFIG_JD_P10_MIR3DA_STOCK_FILTER
	if (mira_filter.mode == P10_MIRA_XYZ ||
	    mira_filter.mode == P10_MIRA_XY) {
		ret = p10_mira_filtered(mira, &mira_filter, x, y, z);
		if (!ret)
			*status = SENSOR_STATUS_ACCURACY_MEDIUM;
		return ret;
	}
#endif
	ret = p10_xyz(mira, x, y, z);
	if (!ret)
		*status = SENSOR_STATUS_ACCURACY_LOW;
	return ret;
}

static int mira_sample(int *x, int *y, int *z, int *status)
{
	int ret = -EAGAIN;

	mutex_lock(&mira_lock);
	if (mira && ready && requested && !sleeping)
		ret = mira_read(x, y, z, status);
	mutex_unlock(&mira_lock);
	return ret;
}

static int mira_batch(int flag, int64_t ns, int64_t latency)
{
	/* MTK polls in integer ms. Never allow a zero-delay timer. */
	return ns >= 1000000 && ns <= 10000000000LL && !latency ? 0 : -EINVAL;
}

static int mira_probe(struct i2c_client *c, const struct i2c_device_id *id)
{
	static const u8 addr[] = { 0x27, 0x26 };
	struct i2c_client *target;
	unsigned int i;
	int ret = -EBUSY;

	if (c->adapter->nr != 1 || c->flags ||
	    !of_device_is_compatible(c->dev.of_node, "mediatek,gsensor") ||
	    !i2c_check_functionality(c->adapter, I2C_FUNC_I2C))
		return -ENODEV;

	mutex_lock(&mira_lock);
	if (mira)
		goto out;
	for (i = 0; i < ARRAY_SIZE(addr); i++) {
		target = c->addr == addr[i] ? c :
			i2c_new_dummy(c->adapter, addr[i]);
		if (!target) {
			ret = -EBUSY;
			break;
		}
		ret = p10_match_mira(target);
		if (!ret) {
			mira = target;
#ifdef CONFIG_JD_P10_MIR3DA_STOCK_FILTER
			memset(&mira_filter, 0, sizeof(mira_filter));
#endif
			ready = true;
			sleeping = false;
			requested = false;
			dev_info(&c->dev, "JD_MIRA addr=%02x id=13/00 idle\n",
				 target->addr);
			break;
		}
		if (target != c)
			i2c_unregister_device(target);
		if (ret != -ENXIO && ret != -EREMOTEIO)
			break;
	}
out:
	mutex_unlock(&mira_lock);
	if (ret)
		dev_warn(&c->dev, "JD_MIRA probe failed %d\n", ret);
	return ret;
}

static int mira_remove(struct i2c_client *c)
{
	mutex_lock(&mira_lock);
	if (mira && ready && requested && !sleeping)
		p10_power(mira, false);
	if (mira && mira != c)
		i2c_unregister_device(mira);
	mira = NULL;
	ready = false;
	mutex_unlock(&mira_lock);
	return 0;
}

static int __maybe_unused mira_suspend(struct device *dev)
{
	int ret = 0;

	mutex_lock(&mira_lock);
	if (ready && requested)
		ret = p10_power(mira, false);
	if (!ret)
		sleeping = true;
	mutex_unlock(&mira_lock);
	return ret;
}

static int __maybe_unused mira_resume(struct device *dev)
{
	int ret;

	mutex_lock(&mira_lock);
	ret = requested ? mira_configure(mira) : p10_match_mira(mira);
	ready = !ret;
	sleeping = false;
	mutex_unlock(&mira_lock);
	return ret;
}

static SIMPLE_DEV_PM_OPS(mira_pm, mira_suspend, mira_resume);

static const struct of_device_id mira_of[] = {
	{ .compatible = "mediatek,gsensor" }, {}
};
static const struct i2c_device_id mira_ids[] = {
	{ "jd_p10_mir3da", 0 }, {}
};
static struct i2c_driver mira_driver = {
	.driver = {
		.name = "jd_p10_mir3da",
		.of_match_table = mira_of,
		.pm = &mira_pm,
	},
	.probe = mira_probe,
	.remove = mira_remove,
	.id_table = mira_ids,
};

static int mira_start(void)
{
	struct acc_data_path data = {
		.get_data = mira_sample,
		.vender_div = 1000,
	};
	struct acc_control_path ctl = {
		.enable_nodata = mira_enable,
		.batch = mira_batch,
		.flush = acc_flush_report,
	};
	int ret = i2c_add_driver(&mira_driver);

	if (ret)
		return ret;
	mutex_lock(&mira_lock);
	ret = ready ? 0 : -ENODEV;
	mutex_unlock(&mira_lock);
	if (!ret)
		ret = acc_register_data_path(&data);
	if (!ret)
		ret = acc_register_control_path(&ctl);
	if (ret)
		i2c_del_driver(&mira_driver);
	else
		pr_info("JD_MIRA MTK polling registered\n");
	return ret;
}

static int mira_stop(void)
{
	i2c_del_driver(&mira_driver);
	return 0;
}

static struct acc_init_info mira_info = {
	.name = "jd_p10_mir3da",
	.init = mira_start,
	.uninit = mira_stop,
};

static int __init mira_init(void)
{
	return acc_driver_add(&mira_info);
}
module_init(mira_init);
