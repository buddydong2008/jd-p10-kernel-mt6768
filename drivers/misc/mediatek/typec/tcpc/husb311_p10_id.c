// SPDX-License-Identifier: GPL-2.0
/* K106 preflight only. Never claim the GPIO, acknowledge alerts or reset. */
#include <linux/module.h>
#include "inc/husb311-p10.h"

#ifdef CONFIG_JD_P10_PORT_OBSERVE
/* Two passes in reverse order bracket the sample. No ALERT, RX or trim. */
static int p10_port_sample(struct i2c_client *client, u8 *data)
{
	static const u8 regs[] = { 0x1a, 0x1d, 0x1e, 0x97 };
	int i, ret;
	u8 value;

	for (i = 0; i < ARRAY_SIZE(regs); i++) {
		ret = i2c_smbus_read_i2c_block_data(client, regs[i], 1, data + i);
		if (ret != 1)
			return ret < 0 ? ret : -EIO;
	}
	for (i = ARRAY_SIZE(regs) - 1; i >= 0; i--) {
		ret = i2c_smbus_read_i2c_block_data(client, regs[i], 1, &value);
		if (ret != 1)
			return ret < 0 ? ret : -EIO;
		if (value != data[i])
			return -EAGAIN;
	}
	return 0;
}

static ssize_t p0_port_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	u8 d[4];
	u64 start = ktime_get_boottime_ns();
	int ret = p10_port_sample(to_i2c_client(dev), d);

	if (ret)
		return ret;
	return scnprintf(buf, PAGE_SIZE,
			 "%llu %llu 1a=%02x 1d=%02x 1e=%02x 97=%02x\n",
			 start, ktime_get_boottime_ns(), d[0], d[1], d[2], d[3]);
}
static DEVICE_ATTR(p0_port, 0400, p0_port_show, NULL);

static int p10_id_remove(struct i2c_client *client)
{
	device_remove_file(&client->dev, &dev_attr_p0_port);
	return 0;
}
#endif

static int p10_id_probe(struct i2c_client *client,
			const struct i2c_device_id *id)
{
	int gpio, ret, did;

	gpio = p10_husb_gpio(client);
	if (gpio < 0)
		return gpio;
	if (!i2c_check_functionality(client->adapter,
				     I2C_FUNC_SMBUS_READ_I2C_BLOCK))
		return -EOPNOTSUPP;
	ret = p10_husb_identity(client);
	if (ret) {
		dev_err(&client->dev, "HUSB311 identity failed: %d\n", ret);
		return ret;
	}
	did = p10_husb_word(client, 0x04);
	if (did < 0)
		return did;
	dev_info(&client->dev,
		 "ID only vid=0x%04x pid=0x%04x did=0x%04x gpio=%d (no reset, no TCPC)\n",
		 P10_HUSB_VID, P10_HUSB_PID, did, gpio);
#ifdef CONFIG_JD_P10_PORT_OBSERVE
	ret = device_create_file(&client->dev, &dev_attr_p0_port);
	if (ret)
		return ret;
#endif
	return 0;
}

static const struct of_device_id p10_id_of[] = {
	{ .compatible = "hynetek,husb311" },
	{ }
};
MODULE_DEVICE_TABLE(of, p10_id_of);

static struct i2c_driver p10_id_driver = {
	.driver = {
		.name = "husb311-p10-id",
		.of_match_table = p10_id_of,
	},
	.probe = p10_id_probe,
#ifdef CONFIG_JD_P10_PORT_OBSERVE
	.remove = p10_id_remove,
#endif
};
builtin_i2c_driver(p10_id_driver);

MODULE_LICENSE("GPL");
