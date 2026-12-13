// SPDX-License-Identifier: GPL-2.0
/*
 * JD P10, one-shot board identification. No reset, IRQ, power, calibration,
 * address mutation or client binding. I2C register reads send a selector.
 * The downstream image remaps clients; never borrow another client's address.
 */
#include <linux/i2c.h>
#include <linux/init.h>
#include <linux/of.h>

#define P10_TAG "JD_SENSOR "

static int __init p10_sensor_read(struct i2c_client *client, u16 addr,
				  u8 reg, u8 *out, u8 len)
{
	struct i2c_client *reserved = NULL;
	struct i2c_msg msgs[] = {
		{ .addr = addr, .len = 1, .buf = &reg },
		{ .addr = addr, .flags = I2C_M_RD, .len = len, .buf = out },
	};
	int ret;

	if (client->addr != addr) {
		reserved = i2c_new_dummy(client->adapter, addr);
		if (!reserved)
			return -EBUSY;
	}
	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (reserved)
		i2c_unregister_device(reserved);
	return ret < 0 ? ret : (ret == ARRAY_SIZE(msgs) ? 0 : -EIO);
}

static void __init p10_sensor_probe_one(struct i2c_client *c, bool accel)
{
	u8 id[2] = { 0 };
	int ret;
	u16 addr;

	if (c->adapter->nr != 1 || c->flags || c->dev.driver ||
	    !i2c_check_functionality(c->adapter, I2C_FUNC_I2C)) {
		dev_info(&c->dev, P10_TAG "skip bus, flags, owner or adapter\n");
		return;
	}

	if (!accel) {
		ret = p10_sensor_read(c, 0x57, 0x3e, id, 2);
		if (ret)
			dev_info(&c->dev, P10_TAG "alsps addr=57 err=%d\n", ret);
		else
			dev_info(&c->dev, P10_TAG "alsps addr=57 pid=%02x vid=%02x\n",
				 id[0], id[1]);
		return;
	}

	/* Prefer the candidate implied by the JD P10 boot log. One try each.
	 * This diagnostic deliberately does not reproduce six NACKs.
	 */
	for (addr = 0x27; addr >= 0x26; --addr) {
		ret = p10_sensor_read(c, addr, 0x01, id, 1);
		if (ret) {
			dev_info(&c->dev, P10_TAG "acc addr=%02x err=%d\n",
				 addr, ret);
			if (ret != -ENXIO && ret != -EREMOTEIO)
				break;
			continue;
		}
		dev_info(&c->dev, P10_TAG "acc addr=%02x id=%02x\n",
			 addr, id[0]);
		if (id[0] == 0x13)
			break;
	}
}

static void __init p10_sensor_node(const char *compat, bool accel)
{
	struct device_node *np;
	struct i2c_client *c;
	bool found = false;

	for_each_compatible_node(np, NULL, compat) {
		if (!of_device_is_available(np))
			continue;
		found = true;
		c = of_find_i2c_device_by_node(np);
		if (!c) {
			pr_info(P10_TAG "%s no registered client\n", compat);
			continue;
		}
		device_lock(&c->dev);
		if (device_is_registered(&c->dev))
			p10_sensor_probe_one(c, accel);
		device_unlock(&c->dev);
		put_device(&c->dev);
	}
	if (!found)
		pr_info(P10_TAG "%s no available DT node\n", compat);
}

static int __init p10_sensor_identity_init(void)
{
	p10_sensor_node("mediatek,gsensor", true);
	p10_sensor_node("mediatek,alsps", false);
	return 0;
}
late_initcall_sync(p10_sensor_identity_init);
