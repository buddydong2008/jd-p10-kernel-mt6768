// SPDX-License-Identifier: GPL-2.0
/* JD P10 only. The exact A1901 image fixes both profile offsets and sizes. */
#include <crypto/hash.h>
#include <linux/firmware.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/slab.h>
#include "jd-p10-aw.h"

#define P10_ACF "aw87xxx_acf.bin"
#define P10_ACF_SIZE 2376

static const u8 acf_sha256[] = {
	0xc1, 0x04, 0xc7, 0xd8, 0x59, 0x2f, 0x1f, 0xda,
	0xcc, 0xa4, 0xd1, 0x32, 0x87, 0xce, 0xcd, 0x09,
	0x77, 0x3b, 0x24, 0x57, 0x18, 0x9b, 0xbd, 0xdf,
	0x9f, 0xea, 0x43, 0x49, 0xd6, 0xbb, 0xdc, 0x73
};

static DEFINE_MUTEX(pair_lock);
static struct i2c_client *amp[2];
static bool playing, dirty, blocked;

static int verify_acf(const struct firmware *fw)
{
	struct crypto_shash *tfm;
	struct shash_desc *desc;
	u8 digest[sizeof(acf_sha256)];
	int ret;

	if (fw->size != P10_ACF_SIZE)
		return -EINVAL;
	tfm = crypto_alloc_shash("sha256", 0, 0);
	if (IS_ERR(tfm))
		return PTR_ERR(tfm);
	if (crypto_shash_digestsize(tfm) != sizeof(digest)) {
		ret = -EINVAL;
		goto out;
	}
	desc = kzalloc(sizeof(*desc) + crypto_shash_descsize(tfm), GFP_KERNEL);
	if (!desc) {
		ret = -ENOMEM;
		goto out;
	}
	desc->tfm = tfm;
	ret = crypto_shash_digest(desc, fw->data, fw->size, digest);
	kfree(desc);
	if (!ret && memcmp(digest, acf_sha256, sizeof(digest)))
		ret = -EBADMSG;
out:
	crypto_free_shash(tfm);
	return ret;
}

static int identify(struct i2c_client *client)
{
	int id = i2c_smbus_read_byte_data(client, 0);

	if (id < 0)
		return id;
	return id == 0x76 ? 0 : -ENODEV;
}

/* Call with pair_lock held. A failed Off is sticky until a successful retry. */
static int pair_off(void)
{
	int i, ret, first = 0;

	if (!dirty)
		return 0;
	playing = false;
	for (i = 0; i < 2; i++) {
		ret = amp[i] ? i2c_smbus_write_byte_data(amp[i], 1, 0) : -ENODEV;
		if (ret && !first)
			first = ret;
	}
	dirty = !!first;
	if (first)
		pr_err("JD_AW Off incomplete: %d\n", first);
	return first;
}

static int pair_start(const struct firmware *fw)
{
	/* Section payload follows the 60-byte header and 4-byte count. */
	static const int music[] = { 1216 + 64, 1852 + 64 };
	int i, j, ret;

	ret = verify_acf(fw);
	if (ret)
		return ret;
	for (i = 0; i < 2; i++) {
		ret = identify(amp[i]);
		if (ret)
			return ret;
	}

	dirty = true;
	for (i = 0; i < 2; i++) {
		ret = i2c_smbus_write_byte_data(amp[i], 0, 0xaa);
		if (ret)
			goto fail;
	}
	for (i = 0; i < 2; i++) {
		const u8 *p = fw->data + music[i];

		for (j = 0; j < 76; j += 2) {
			ret = i2c_smbus_write_byte_data(amp[i], p[j], p[j + 1]);
			if (ret)
				goto fail;
		}
	}
	playing = true;
	return 0;
fail:
	pair_off();
	return ret;
}

int jd_p10_aw_event(bool on)
{
	const struct firmware *fw;
	int ret = 0;

	mutex_lock(&pair_lock);
	if (!on) {
		ret = pair_off();
	} else if (blocked || !amp[0] || !amp[1]) {
		ret = -ENODEV;
	} else if (!playing) {
		ret = pair_off();
		if (ret)
			goto out;
		/* No helper wait, loader fallback or firmware search path change. */
		ret = request_firmware_direct(&fw, P10_ACF, &amp[0]->dev);
		if (!ret) {
			ret = pair_start(fw);
			release_firmware(fw);
		}
	}
out:
	mutex_unlock(&pair_lock);
	return ret;
}

static int jd_aw_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	u32 index;
	int slot, ret;

	if (!client->dev.of_node || client->adapter->nr != 7 ||
	    !i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA))
		return -ENODEV;
	if (of_property_read_u32(client->dev.of_node, "dev_index", &index))
		return -EINVAL;
	if (client->addr == 0x58 && index == 0)
		slot = 0;
	else if (client->addr == 0x5a && index == 2)
		slot = 1;
	else
		return -ENODEV;

	mutex_lock(&pair_lock);
	ret = amp[slot] ? -EBUSY : identify(client);
	if (!ret) {
		amp[slot] = client;
		dev_info(&client->dev, "JD_AW idx=%u id=76\n", index);
	}
	mutex_unlock(&pair_lock);
	return ret;
}

static int jd_aw_remove(struct i2c_client *client)
{
	mutex_lock(&pair_lock);
	pair_off();
	amp[client->addr == 0x58 ? 0 : 1] = NULL;
	mutex_unlock(&pair_lock);
	return 0;
}

static void jd_aw_shutdown(struct i2c_client *client)
{
	mutex_lock(&pair_lock);
	blocked = true;
	pair_off();
	mutex_unlock(&pair_lock);
}

static const struct of_device_id jd_aw_of_match[] = {
	{ .compatible = "awinic,aw87xxx_pa" },
	{}
};

static struct i2c_driver jd_aw_driver = {
	.driver = {
		.name = "jd-p10-aw",
		.of_match_table = jd_aw_of_match,
		.suppress_bind_attrs = true,
	},
	.probe = jd_aw_probe,
	.remove = jd_aw_remove,
	.shutdown = jd_aw_shutdown,
};
builtin_i2c_driver(jd_aw_driver);
MODULE_FIRMWARE(P10_ACF);
MODULE_LICENSE("GPL");
