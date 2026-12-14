/* SPDX-License-Identifier: GPL-2.0 */
/* JD P10 engineering build. Caller owns the client and serializes all I/O. */
#ifndef JD_P10_SENSOR_IO_H
#define JD_P10_SENSOR_IO_H

static inline int p10_read(struct i2c_client *c, u8 reg, u8 *data, u16 count)
{
	struct i2c_msg msgs[] = {
		{ .addr = c->addr, .len = 1, .buf = &reg },
		{ .addr = c->addr, .flags = I2C_M_RD, .len = count, .buf = data },
	};
	int ret = i2c_transfer(c->adapter, msgs, 2);

	return ret < 0 ? ret : (ret == 2 ? 0 : -EIO);
}

static inline int p10_write(struct i2c_client *c, u8 reg, u8 value)
{
	u8 data[] = { reg, value };
	int ret = i2c_master_send(c, data, 2);

	return ret < 0 ? ret : (ret == 2 ? 0 : -EIO);
}

static inline int p10_match_mira(struct i2c_client *c)
{
	u8 id;
	int ret = p10_read(c, 0x01, &id, 1);

	if (ret || id != 0x13)
		return ret ? ret : -ENODEV;
	ret = p10_read(c, 0x14, &id, 1);
	if (ret)
		return ret;
	return id == 0 ? 0 : -ENODEV;
}

static inline int p10_update(struct i2c_client *c, u8 reg, u8 mask, u8 value)
{
	u8 old;
	int ret = p10_read(c, reg, &old, 1);

	if (ret)
		return ret;
	return p10_write(c, reg, (old & ~mask) | (value & mask));
}

static inline int p10_power(struct i2c_client *c, bool active)
{
	return p10_update(c, 0x11, 0x80, active ? 0 : 0x80);
}

/* NSA_NTO descriptor at stock VA ffffff80096c8578, offsets 18 and 26. */
static inline int p10_configure(struct i2c_client *c, bool active)
{
	static const u8 seq[][3] = {
		{ 0x0f, 0xf3, 0x61 }, { 0x11, 0xff, 0x3e },
		{ 0x10, 0xff, 0x07 }, { 0x17, 0xff, 0x00 },
		{ 0x1a, 0xff, 0x00 }, { 0x7f, 0xff, 0x83 },
		{ 0x7f, 0xff, 0x69 }, { 0x7f, 0xff, 0xbd },
		{ 0x20, 0x0f, 0x05 },
	};
	unsigned int i;
	int ret = p10_match_mira(c);

	if (ret)
		return ret;
	ret = p10_update(c, 0, 0x24, 0x24);
	if (ret)
		return ret;
	msleep(5);
	for (i = 0; i < ARRAY_SIZE(seq); i++) {
		ret = p10_update(c, seq[i][0], seq[i][1], seq[i][2]);
		if (ret) {
			p10_power(c, false);
			return ret;
		}
	}
	msleep(10);
	return p10_power(c, active);
}

static inline int p10_axis(const u8 *p)
{
	int raw = (s16)(p[0] | (p[1] << 8)) >> 3;

	return raw * 9807 / 1024;
}

static inline int p10_xyz(struct i2c_client *c, int *x, int *y, int *z)
{
	u8 data[6];
	int ret = p10_read(c, 0x02, data, sizeof(data));

	if (ret)
		return ret;
	/* JD P10 stock bma=2 -> MTK direction 1. */
	*x = p10_axis(data + 2);
	*y = -p10_axis(data);
	*z = p10_axis(data + 4);
	return 0;
}
/* Stock STK PID/VID, ALS only. Do not take over a running PS/IRQ path. */
static inline int p10_match_stk(struct i2c_client *c)
{
	u8 id[2];
	int ret = p10_read(c, 0x3e, id, 2);

	if (ret)
		return ret;
	return id[0] == 0x5b && !id[1] ? 0 : -ENODEV;
}

static inline int p10_als_power(struct i2c_client *c, bool active)
{
	u8 state, irq, old;
	int ret = p10_match_stk(c);

	if (ret)
		return ret;
	ret = p10_read(c, 0, &state, 1);
	if (ret)
		return ret;
	if (!active)
		return state == 2 ? p10_write(c, 0, 0) : (state ? -EBUSY : 0);
	ret = p10_read(c, 4, &irq, 1);
	if (ret || state || irq)
		return ret ? ret : -EBUSY;
	ret = p10_read(c, 2, &old, 1);
	if (ret)
		return ret;
	ret = p10_write(c, 2, 0x32);
	if (ret)
		return ret;
	ret = p10_write(c, 0, 2);
	if (ret) {
		p10_write(c, 0, 0);
		p10_write(c, 2, old);
	}
	return ret;
}

static inline int p10_light(struct i2c_client *c, int *last, int *value,
			    int *unfiltered)
{
	u8 data[2];
	int raw;
	int ret = p10_read(c, 0x13, data, 2);

	if (ret)
		return ret;
	raw = (data[0] << 8) | data[1];
	*unfiltered = raw;
	if (raw <= 2 || raw - *last >= 10 || *last - raw >= 10)
		*last = raw;
	*value = raw <= 2 ? 0 : *last;
	return 0;
}
#endif
