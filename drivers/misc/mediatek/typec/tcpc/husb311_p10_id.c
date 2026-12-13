// SPDX-License-Identifier: GPL-2.0
/* K106 preflight only. Never claim the GPIO, acknowledge alerts or reset. */
#include <linux/module.h>
#include "inc/husb311-p10.h"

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
};
builtin_i2c_driver(p10_id_driver);

MODULE_LICENSE("GPL");
