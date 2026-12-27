// SPDX-License-Identifier: GPL-2.0
/* Host-only synthetic kernel services and tests for the full AW pair source. */
#define _CRT_SECURE_NO_WARNINGS
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef NDEBUG
#error assertions required
#endif
/* Keep injected failures non-interactive on all host C libraries. */
#undef assert
#define assert(cond) do { if (!(cond)) { \
	fprintf(stderr, "AW assertion failed at line %d: %s\n", __LINE__, #cond); \
	exit(41); \
} } while (0)
#ifndef EBADMSG
#define EBADMSG 74
#endif
#ifndef ESHUTDOWN
#define ESHUTDOWN 108
#endif
#ifndef ENODEV
#define ENODEV 19
#endif
typedef unsigned char u8;
typedef uint32_t u32;
struct device_node { int match, index; };
struct device { struct device_node *of_node; };
struct adapter { int nr; };
struct i2c_client { struct device dev; struct adapter *adapter; unsigned int addr, flags; };
struct i2c_device_id { int dummy; };
struct of_device_id { const char *compatible; };
struct i2c_driver {
	struct {
		const char *name;
		const struct of_device_id *of_match_table;
		bool suppress_bind_attrs;
	} driver;
	int (*probe)(struct i2c_client *, const struct i2c_device_id *);
	int (*remove)(struct i2c_client *);
	void (*shutdown)(struct i2c_client *);
};
#define builtin_i2c_driver(d) static struct i2c_driver *registration = &(d)
#define MODULE_FIRMWARE(s) static const char *advertised = s
#define MODULE_LICENSE(s) static const char *license_name = s
#define GFP_KERNEL 0xc0
#define THIS_MODULE NULL

static int held, errors, warnings, successes, allow_bus, submitting;
static int live, bad_alloc, tfm_error, digests, digest_error, bad_size, desc_oom;
static int writes, reads, fault1, fault2, invalid_id, bus_error, supports = 1;
static unsigned int trace[512];
static u8 reference[2376], payload[2376];
#define DEFINE_MUTEX(m) int m
#define mutex_lock(m) do { assert(!held && !*(m)); held = *(m) = 1; } while (0)
#define mutex_unlock(m) do { assert(held && *(m)); held = *(m) = 0; } while (0)
#define pr_err(...) ((void)++errors)
#define pr_warn(...) ((void)++warnings)
#define pr_info(...) ((void)++successes)
#define dev_info(...) ((void)0)
#define I2C_CLIENT_TEN 0x10
#define I2C_CLIENT_SLAVE 0x20
#define I2C_FUNC_SMBUS_BYTE_DATA 1
#define i2c_check_functionality(a, b) (supports && (b) == I2C_FUNC_SMBUS_BYTE_DATA)
static int of_device_is_compatible(const struct device_node *n, const char *name)
{
	assert(!strcmp(name, "awinic,aw87xxx_pa"));
	return n->match;
}
static int of_property_read_u32(const struct device_node *n, const char *name, u32 *out)
{
	assert(!strcmp(name, "dev_index"));
	if (n->index < 0)
		return -EINVAL;
	*out = (u32)n->index;
	return 0;
}
static int i2c_smbus_read_byte_data(struct i2c_client *dev, int reg)
{
	assert(held && allow_bus && !reg);
	reads++;
	if (dev->addr == (unsigned int)bus_error)
		return -EIO;
	return dev->addr == (unsigned int)invalid_id ? 0x75 : 0x76;
}
static int i2c_smbus_write_byte_data(struct i2c_client *dev, int reg, int val)
{
	assert(held && allow_bus && writes < 512);
	trace[writes++] = (dev->addr << 16) | (unsigned int)(reg << 8) | (unsigned int)val;
	return (writes == fault1 || writes == fault2) ? -EIO : 0;
}

static void *allocate(size_t n, int fail)
{
	void *p;
	if (fail)
		return NULL;
	p = calloc(1, n);
	assert(p);
	live++;
	return p;
}
#define kmalloc(n, gfp) allocate((n), bad_alloc)
#define kzalloc(n, gfp) allocate((n), desc_oom)
static void kfree(void *p)
{
	if (p) {
		assert(--live >= 0);
		free(p);
	}
}

struct work_struct { void (*fn)(struct work_struct *); };
struct delayed_work { struct work_struct work; unsigned long delay; int queued; };
#define DECLARE_DELAYED_WORK(name, fn) struct delayed_work name = { { fn }, 0, 0 }
#define system_wq ((void *)0)
#define time_before(a, b) ((long)((a) - (b)) < 0)
#define msecs_to_jiffies(ms) ((unsigned long)(ms)/4UL)
static unsigned long jiffies;
static void mod_delayed_work(void *wq, struct delayed_work *w, unsigned long delay)
{
	assert(held && wq == system_wq);
	w->queued = 1;
	w->delay = delay;
}
static void cancel_delayed_work(struct delayed_work *w)
{
	assert(held);
	w->queued = 0;
}

struct crypto_shash { int dummy; };
struct shash_desc { struct crypto_shash *tfm; };
static struct crypto_shash sha;
static struct crypto_shash *crypto_alloc_shash(const char *name, int type, int mask)
{
	assert(!held && !strcmp(name, "sha256") && !type && !mask);
	return tfm_error ? NULL : &sha;
}
#define IS_ERR(x) (!(x))
#define PTR_ERR(x) (-EIO)
#define crypto_shash_digestsize(x) (bad_size ? 31u : 32u)
#define crypto_shash_descsize(x) 8u
#define crypto_free_shash(x) assert((x) == &sha)
static int crypto_shash_digest(struct shash_desc *, const u8 *, size_t, u8 *);

struct firmware { size_t size; const u8 *data; };
static struct firmware fake = { sizeof(payload), payload };
struct ticket {
	void *arg;
	void (*finish)(const struct firmware *, void *);
};
static int submitted, accepted, releases, submit_error, completed, delivered;
static struct ticket queue[128];
static int request_firmware_nowait(void *module, bool event, const char *name,
				  struct device *dev, int flags, void *arg,
				  void (*finish)(const struct firmware *, void *))
{
	assert(held && submitting && !allow_bus && !module && event);
	assert(!strcmp(name, "aw87xxx_acf.bin") && dev->of_node->index == 0);
	assert(flags == GFP_KERNEL && arg && finish && accepted < 128);
	submitted++;
	if (submit_error)
		return submit_error;
	queue[accepted].arg = arg;
	queue[accepted++].finish = finish;
	return 0;
}
static void release_firmware(const struct firmware *fw)
{
	assert(!held && !allow_bus && fw == &fake);
	releases++;
}

#include "aw-under-test.h"

static int crypto_shash_digest(struct shash_desc *desc, const u8 *data, size_t count, u8 *digest)
{
	assert(!held && desc->tfm == &sha && count == sizeof(reference) && data);
	digests++;
	memcpy(digest, acf_sha256, sizeof(acf_sha256));
	if (memcmp(reference, data, count))
		digest[0] ^= 1;
	return digest_error;
}

static struct adapter bus = { 7 };
static struct device_node n0 = { 1, 0 }, n2 = { 1, 2 };
static struct i2c_client x = { { &n0 }, &bus, 0x58, 0 };
static struct i2c_client y = { { &n2 }, &bus, 0x5a, 0 };

struct snd_soc_card { struct device *dev; };
struct snd_soc_dapm_context { struct snd_soc_card *card; };
struct snd_soc_dapm_widget { struct snd_soc_dapm_context *dapm; };
struct snd_kcontrol { int unused; };

static struct snd_soc_card card0 = { &x.dev };
static struct snd_soc_dapm_context ctx0 = { &card0 };
static struct snd_soc_dapm_widget widget0 = { &ctx0 };
static int routed_errors;
#undef dev_info
#define dev_info(dev, ...) ((void)(dev))
#define dev_err(dev, ...) ((void)++routed_errors)
#define SND_SOC_DAPM_POST_PMU 2
#define SND_SOC_DAPM_PRE_PMD 4
#define mt6768_mt6358_spk_amp_event baseline_event
#include "aw-event.h"
#undef mt6768_mt6358_spk_amp_event
#define CONFIG_JD_P10_AW_PAIR 1
#include "aw-event.h"

static int bind(struct i2c_client *dev)
{
	int rc;

	allow_bus = 1;
	rc = registration->probe(dev, NULL);
	allow_bus = 0;
	return rc;
}

static void detach(struct i2c_client *dev)
{
	allow_bus = 1;
	assert(!registration->remove(dev));
	allow_bus = 0;
}

static int event(bool on)
{
	int seen = routed_errors;
	int rc;

	allow_bus = 1;
	rc = mt6768_mt6358_spk_amp_event(&widget0, NULL, on ? 2 : 4);
	allow_bus = 0;
	assert(routed_errors == seen + !!rc);
	return rc;
}

static void shutdown_pair(struct i2c_client *dev)
{
	allow_bus = 1;
	registration->shutdown(dev);
	allow_bus = 0;
}

static void run_worker(void)
{
	assert(!held && !allow_bus);
	submitting = 1;
	load_work.work.fn(&load_work.work);
	submitting = 0;
	assert(!held);
}

static void fire(unsigned long ticks)
{
	assert(load_work.queued && load_work.delay == ticks);
	jiffies += ticks;
	load_work.queued = 0;
	run_worker();
}

static void complete(int index, const struct firmware *fw)
{
	struct ticket *ticket;

	assert(!held && !allow_bus && index >= 0 && index < accepted);
	ticket = &queue[index];
	assert(ticket->arg && ticket->finish);
	ticket->finish(fw, ticket->arg);
	assert(!held);
	ticket->arg = NULL;
	if (fw)
		delivered++;
	completed++;
	assert(delivered == releases);
}

static void restart(void)
{
	detach(&y);
	assert(!armed && !ready && !pending && !load_work.queued);
	assert(!bind(&y) && armed && attempts == 0);
}

static void probe_checks(void)
{
	assert(!strcmp(registration->driver.name, "jd-p10-aw"));
	assert(!strcmp(registration->driver.of_match_table[0].compatible, "awinic,aw87xxx_pa"));
	assert(registration->driver.suppress_bind_attrs);
	assert(!strcmp(advertised, "aw87xxx_acf.bin") && !strcmp(license_name, "GPL"));
	assert(!baseline_event(&widget0, NULL, 2));
	assert(!baseline_event(&widget0, NULL, 4));
	assert(!mt6768_mt6358_spk_amp_event(&widget0, NULL, 1));
	assert(!mt6768_mt6358_spk_amp_event(&widget0, NULL, 8));
	assert(!writes && !routed_errors);
	assert(event(true) == -ENODEV && !event(false));
	bus.nr = 6;
	assert(bind(&x) == -ENODEV);
	bus.nr = 7;
	x.flags = I2C_CLIENT_TEN;
	assert(bind(&x) == -ENODEV);
	x.flags = I2C_CLIENT_SLAVE;
	assert(bind(&x) == -ENODEV);
	x.flags = 0;
	n0.match = 0;
	assert(bind(&x) == -ENODEV);
	n0.match = 1;
	n0.index = -1;
	assert(bind(&x) == -EINVAL);
	n0.index = 2;
	assert(bind(&x) == -ENODEV);
	n0.index = 0;
	supports = 0;
	assert(bind(&x) == -ENODEV);
	supports = 1;
	assert(!reads && !writes && !armed);
	invalid_id = 0x58;
	assert(bind(&x) == -ENODEV);
	invalid_id = 0;
	assert(!bind(&x) && bind(&x) == -EBUSY && !armed);
	bus_error = 0x5a;
	assert(bind(&y) == -EIO && !armed);
	bus_error = 0;
	assert(event(true) == -ENODEV);
	jiffies = ULONG_MAX-100UL;
	assert(!bind(&y) && armed && load_work.delay == 750);
	assert(!submitted && !writes && event(true) == -EAGAIN);
}

static void failure_checks(void)
{
	int i, first;

	/* Wrap the host tick counter and fire an old timer early. */
	run_worker();
	assert(armed && !attempts && !submitted && load_work.delay == 750);
	bad_alloc = 1;
	fire(750);
	assert(!pending && !submitted && attempts == 1 && armed);
	bad_alloc = 0;
	submit_error = -ENOMEM;
	fire(500);
	assert(!pending && attempts == 2 && !accepted && !live);
	submit_error = 0;
	for (i = 3; i <= 4; ++i) {
		fire(500);
		assert(pending && attempts == (unsigned int)i && live == 1);
		assert(event(true) == -EAGAIN);
		run_worker();
		assert(pending && !armed && !load_work.queued);
		complete(accepted-1, NULL);
	}
	assert(attempts == 4 && !armed && !pending && !live);
	assert(event(true) == -ENOENT && !writes && warnings == 4);
	run_worker();
	assert(attempts == 4 && !armed);
	restart();
	first = accepted;
	for (i = 0; i < 4; i++) {
		fire(i ? 500 : 750);
		complete(accepted-1, NULL);
	}
	assert(accepted == first+4 && !armed && !load_work.queued && !live);
	restart();
	submit_error = -EIO;
	fire(750);
	assert(!armed && !pending && !live && event(true) == -EIO);
	submit_error = 0;
	restart();
	fire(750);
	fake.size--;
	complete(accepted-1, &fake);
	fake.size++;
	assert(!digests && !armed && !ready && event(true) == -EINVAL);
	restart();
	fire(750);
	fake.data = NULL;
	complete(accepted-1, &fake);
	fake.data = payload;
	assert(!digests && !armed && !ready && event(true) == -EINVAL);
	restart();
	fire(750);
	payload[0] ^= 1;
	complete(accepted-1, &fake);
	payload[0] ^= 1;
	assert(digests == 1 && !armed && !ready && event(true) == -EBADMSG);
	restart();
	fire(750);
	tfm_error = 1;
	complete(accepted-1, &fake);
	tfm_error = 0;
	assert(!ready && event(true) == -EIO);
	restart();
	fire(750);
	bad_size = 1;
	complete(accepted-1, &fake);
	bad_size = 0;
	assert(!ready && event(true) == -EINVAL);
	restart();
	fire(750);
	digest_error = -EIO;
	complete(accepted-1, &fake);
	digest_error = 0;
	assert(!ready && event(true) == -EIO);
	restart();
	fire(750);
	desc_oom = 1;
	complete(accepted-1, &fake);
	desc_oom = 0;
	assert(!ready && armed && !live && event(true) == -EAGAIN);
	detach(&y);
	run_worker();
	assert(!ready && !pending && !live && !armed && !writes);
	assert(!bind(&y));
}

static void lifetime_checks(void)
{
	int stale, current, old_warnings, i;

	for (i = 0; i < 4; i++) {
		stale = accepted;
		fire(750);
		assert(pending && live == 1);
		restart();
		run_worker();
		assert(!pending && !attempts && armed);
		current = accepted;
		fire(750);
		assert(current == stale+1 && pending && live == 2);
		assert(queue[current].arg != queue[stale].arg);
		old_warnings = warnings;
		assert(event(true) == -EAGAIN && !event(false) && !writes);
		if (i & 1)
			complete(current, &fake);
		complete(stale, (i & 2) ? NULL : &fake);
		assert(warnings == old_warnings && !armed && !load_work.queued);
		assert(!writes && live == 1);
		if (!(i & 1)) {
			assert(pending == queue[current].arg && !ready);
			complete(current, &fake);
		}
		assert(ready && !pending && !playing && !writes && live == 1);
		assert(successes == i+1 && attempts == 1 && !load_error);
		if (i < 3)
			restart();
	}
}

static void trace_checks(void)
{
	int i, j, requests = submitted;

	bus_error = 0x58;
	assert(event(true) == -EIO && !writes);
	bus_error = 0;
	invalid_id = 0x5a;
	assert(event(true) == -ENODEV && !writes);
	invalid_id = 0;
	assert(!baseline_event(&widget0, NULL, 2) && !writes);
	assert(!event(true) && dirty && playing && writes == 78);
	assert(!baseline_event(&widget0, NULL, 4) && playing && writes == 78);
	assert(trace[0] == 0x5800aa && trace[1] == 0x5a00aa);
	for (j = 0; j < 76; j++) {
		int offset = (j < 38 ? 1280 : 1916) + 2*(j % 38);
		unsigned int expected = (j < 38 ? 0x580000u : 0x5a0000u) |
			((unsigned int)reference[offset] << 8) | reference[offset+1];

		assert(trace[j+2] == expected);
	}
	assert(!event(true) && writes == 78);
	assert(!event(false) && !playing && !dirty && writes == 80);
	assert(trace[78] == 0x580100 && trace[79] == 0x5a0100);
	assert(!event(false) && writes == 80);

	for (i = 1; i <= 78; ++i) {
		/* One failed write, then the same fault plus either rollback write. */
		for (j = 0; j <= 2; ++j) {
			writes = 0;
			fault1 = i;
			fault2 = j ? i+j : 0;
			assert(event(true) == -EIO && !playing && dirty == (j != 0));
			assert(writes == i+2 && trace[i] == 0x580100 && trace[i+1] == 0x5a0100);
			fault1 = fault2 = 0;
			assert(!event(false) && !dirty && writes == i+(j ? 4 : 2));
		}
	}
	for (i = 79; i <= 80; ++i) {
		writes = 0;
		fault1 = i;
		assert(!event(true));
		assert(event(false) == -EIO && dirty && !playing && writes == 80);
		fault1 = 81;
		assert(event(true) == -EIO && dirty && !playing && writes == 82);
		fault1 = 0;
		assert(!event(false) && !dirty && writes == 84);
	}
	assert(errors == 160 && submitted == requests);
}

static void teardown_checks(void)
{
	int stale;

	writes = 0;
	assert(!event(true));
	fault1 = 79;
	detach(&x);
	assert(!playing && dirty && !ready && !live && writes == 80);
	assert(event(true) == -ENODEV);
	fault1 = 0;
	assert(!bind(&x) && writes == 80);
	assert(!event(false) && !dirty && writes == 82);
	stale = accepted;
	fire(750);
	detach(&x);
	assert(!pending && live == 1 && !bind(&x));
	fire(750);
	complete(accepted-1, &fake);
	assert(!event(true) && writes == 160);
	fault1 = 162;
	shutdown_pair(&x);
	assert(blocked && !playing && dirty && !ready && writes == 162);
	fault1 = 0;
	shutdown_pair(&y);
	assert(!dirty && writes == 164);
	complete(stale, &fake);
	run_worker();
	assert(blocked && !ready && !pending && !armed && !live);
	assert(event(true) == -ENODEV && !event(false));
	detach(&x);
	detach(&y);
	assert(bind(&x) == -ESHUTDOWN && writes == 164);
	assert(!held && completed == accepted && delivered == releases);
}

int main(void)
{
	size_t i;
	unsigned int byte;

	for (i = 0; i < sizeof(reference); ++i) {
		assert(scanf("%2x", &byte) == 1);
		reference[i] = payload[i] = (u8)byte;
	}
	probe_checks();
	failure_checks();
	lifetime_checks();
	trace_checks();
	teardown_checks();
	printf("PASS machine=on,off writes=80 faults=80 rollback=156 stale=5 callbacks=%d release=%d live=%d\n",
	       completed, releases, live);
	return 0;
}
