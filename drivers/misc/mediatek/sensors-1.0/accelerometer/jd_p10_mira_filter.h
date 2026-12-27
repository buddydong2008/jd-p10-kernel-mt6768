/* SPDX-License-Identifier: GPL-2.0 */
/* Optional JD P10 comparison with the stock MIR3DA integer transform. */
#ifndef JD_P10_MIRA_FILTER_H
#define JD_P10_MIRA_FILTER_H

#include <linux/kernel.h>

#define P10_MIRA_WINDOW 12

enum p10_mira_mode {
	P10_MIRA_UNKNOWN,
	P10_MIRA_RAW,
	P10_MIRA_XYZ,
	P10_MIRA_XY,
};

/* All fields are protected by mira_lock. History survives standby. */
struct p10_mira_filter {
	enum p10_mira_mode mode;
	s16 history[P10_MIRA_WINDOW][3];
	unsigned int next;
	unsigned int count;
	int bias;
};

/* Match the 0x27 revision reads after configuration, never at probe. */
static enum p10_mira_mode p10_mira_select(struct i2c_client *c)
{
	u8 code, sub, flags, again, family;
	bool zero_z;

	if (c->addr != 0x27)
		return P10_MIRA_RAW;

	if (p10_read(c, 0xc0, &code, 1) || code < 0x40 ||
	    p10_read(c, 0xc1, &sub, 1) || p10_read(c, 0x8f, &flags, 1))
		goto fallback;

	family = code & 0x38;
	if (family == 0x10 || family == 0x18) {
		zero_z = (sub >> 5) == 3 && (family == 0x10 || code == 0x5a);
	} else {
		if (p10_read(c, 0x8f, &again, 1) || flags != again)
			goto fallback;
		zero_z = (sub >> 6) == 3 && !(flags & 1);
	}
	if (p10_read(c, 0xc0, &again, 1) || code != again)
		goto fallback;
	if (code == 0x4b || code == 0x8c || code == 0xca)
		zero_z = true;

	dev_info(&c->dev, "JD_MIRA rev=%02x/%02x/%02x zero_z=%d\n",
		 code, sub, flags, zero_z);
	return zero_z ? P10_MIRA_XY : P10_MIRA_XYZ;

fallback:
	dev_warn(&c->dev, "JD_MIRA revision unavailable, using raw path\n");
	return P10_MIRA_RAW;
}

static bool p10_mira_still(struct p10_mira_filter *f, int x, int y, int z)
{
	s16 *slot = f->history[f->next];
	int axis, i, span = 0;

	slot[0] = x;
	slot[1] = y;
	slot[2] = z;
	f->next = (f->next + 1) % P10_MIRA_WINDOW;
	/* The first test uses samples 2 through 13, inclusive. */
	if (f->count < P10_MIRA_WINDOW) {
		f->count++;
		return false;
	}

	for (axis = 0; axis < 3; axis++) {
		int low = f->history[0][axis];
		int high = low;

		for (i = 1; i < P10_MIRA_WINDOW; i++) {
			int val = f->history[i][axis];

			if (val < low)
				low = val;
			if (val > high)
				high = val;
		}
		span += high - low;
	}
	return span < 60;
}

static int p10_mira_estimate(int x, int y, int z)
{
	int square = 1024 * 1024 - x * x - y * y;
	int root = square > 0 ? (int)int_sqrt(square) : 0;
	int value = root + z % 10;

	return z < 0 ? -value : value;
}

static int p10_mira_vertical(int axis)
{
	int diff = abs(axis) - 1024;
	int scaled = abs(axis) - diff * 70 / 200;

	return axis < 0 ? -scaled : scaled;
}

/* Inputs are signed 13-bit chip counts, before the board-axis mapping. */
static void p10_mira_adjust(struct p10_mira_filter *f, int *x, int *y, int *z)
{
	int a = abs(*x), b = abs(*y);
	int level = *z + f->bias;
	bool along_x = abs(a - 1024) < 200 && b < 200;
	bool along_y = abs(b - 1024) < 200 && a < 200;

	if (a < 200 && b < 200) {
		bool still = p10_mira_still(f, *x, *y, *z);
		int estimate = p10_mira_estimate(*x, *y, level);

		if (!f->bias) {
			if (still)
				f->bias = estimate - level;
			level = estimate;
		} else if (still && abs(abs(level) - 1024) >= 131) {
			f->bias = 0;
			level = estimate;
		}
		*x = *x * 130 / 200;
		*y = *y * 130 / 200;
	} else if (!f->bias) {
		if (along_x || along_y) {
			int value = (along_x ? b : a) * 130 / 200;

			level = level < 0 ? -value : value;
		} else {
			level = p10_mira_estimate(*x, *y, level);
		}
	} else if (along_x) {
		*x = p10_mira_vertical(*x);
		*y = *y * 130 / 200;
	} else if (along_y) {
		*x = *x * 130 / 200;
		*y = p10_mira_vertical(*y);
	}
	*z = level;
}

static int p10_mira_filtered(struct i2c_client *c, struct p10_mira_filter *f,
			     int *x, int *y, int *z)
{
	u8 data[6];
	int a, b, d;
	int ret = p10_read(c, 0x02, data, sizeof(data));

	if (ret)
		return ret;
	a = (s16)(data[0] | (data[1] << 8)) >> 3;
	b = (s16)(data[2] | (data[3] << 8)) >> 3;
	d = (s16)(data[4] | (data[5] << 8)) >> 3;
	if (f->mode == P10_MIRA_XY)
		d = 0;
	p10_mira_adjust(f, &a, &b, &d);
	*x = b * 9807 / 1024;
	*y = -a * 9807 / 1024;
	*z = d * 9807 / 1024;
	return 0;
}

#endif
