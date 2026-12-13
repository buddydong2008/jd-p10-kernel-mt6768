/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _HUSB311_P10_H
#define _HUSB311_P10_H

#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/of_gpio.h>

#define P10_HUSB_VID 0x2e99
#define P10_HUSB_PID 0x0311

/* Check the client and the provider-relative offset before any reset. */
static inline int p10_husb_gpio(struct i2c_client *client)
{
	struct device_node *np = client->dev.of_node;
	struct of_phandle_args args;
	const char *name;
	int ret;

	if (client->addr != 0x4e ||
	    !of_device_is_compatible(np, "hynetek,husb311") ||
	    of_property_read_string(np, "tcpc,name", &name) ||
	    strcmp(name, "type_c_port0"))
		return -ENODEV;
	ret = of_parse_phandle_with_args(np, "husb311pd,intr_gpio",
					 "#gpio-cells", 0, &args);
	if (ret)
		return ret;
	ret = args.args_count == 2 && args.args[0] == 4 && !args.args[1] ?
		0 : -EINVAL;
	of_node_put(args.np);
	if (ret)
		return ret;
	return of_get_named_gpio(np, "husb311pd,intr_gpio", 0);
}

static inline int p10_husb_word(struct i2c_client *client, u8 reg)
{
	u8 bytes[2];
	int i, len;

	for (i = 0; i < 5; i++) {
		len = i2c_smbus_read_i2c_block_data(client, reg, 2, bytes);
		if (len == 2)
			return bytes[0] | (bytes[1] << 8);
		if (i != 4)
			usleep_range(100, 200);
	}
	return len < 0 ? len : -EIO;
}

static inline int p10_husb_identity(struct i2c_client *client)
{
	int vid = p10_husb_word(client, 0x00);
	int pid;

	if (vid < 0)
		return vid;
	if (vid != P10_HUSB_VID)
		return -ENODEV;
	pid = p10_husb_word(client, 0x02);
	if (pid < 0)
		return pid;
	return pid == P10_HUSB_PID ? 0 : -ENODEV;
}
#endif
