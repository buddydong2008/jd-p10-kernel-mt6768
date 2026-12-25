// SPDX-License-Identifier: GPL-2.0
/*
 * JD P10 P0-B: observe the primary charger without changing bootloader
 * settings or claiming the charge-enable line. No charge policy here.
 */
#include <linux/i2c.h>
#include <linux/timekeeping.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/power_supply.h>
#include <linux/pm_wakeup.h>
#include <linux/workqueue.h>
#include <linux/atomic.h>

#include <mt-plat/v1/charger_class.h>
#include <mt-plat/v1/charger_type.h>

/* K188: USB PHY BC1.1 switch around SGM DPDM detection (exported by usb20.c) */
extern void Charger_Detect_Init(void);
extern void Charger_Detect_Release(void);

#ifdef CONFIG_JD_P10_USB_CHRDET
/* K222: BC1.2 ready gate lives in pmic_dummy_chr_type_det.c. */
extern void jd_p10_bc11_ready_gate(void);
#endif

#define SGM_IIN		0x00
#define SGM_CTRL	0x01
#define SGM_ICHG	0x02
#define SGM_PRE_TERM	0x03
#define SGM_VREG	0x04
#define SGM_TIMER	0x05
#define SGM_VINDPM	0x06
#define SGM_VINDPM_OS	0x0f
#define SGM_DPDM_CTRL	0x07
#define SGM_STATUS	0x08
#define SGM_VBUS	0x0a
#define SGM_CHG_DET	0x0d
#define SGM_DPDM_STAT	0x0e
#define SGM_ID		0x0b
#define SGM_PG		BIT(2)
#define SGM_VBUS_GD	BIT(7)
/* K301: REG0A bit0 IINDPM_INT_MASK (datasheet Table 17, p39): 0 allows
 * IINDPM DPM event nINT pulses, 1 masks them while hardware DPM still acts. */
#define SGM_IINDPM_INT_MASK	BIT(0)

/* All ring accesses are serialized by io_lock. No additional bus traffic. */
#define SGM_EVENTS 64
struct sgm_event {
	u64 ns;
	unsigned int irq;
	int value;
	u8 reg;
};

#define SGM_IRQ_ROWS 48
struct sgm_irq_row {
	u64 ns;
	unsigned int irq;
	int history, live, detection;
	int gpio_in, gpio_out;
	int status, vbus;
};

struct sgm4154x {
	struct sgm_irq_row rows[SGM_IRQ_ROWS];
	u64 handled;
	struct i2c_client *client;
	struct power_supply *psy;
	struct charger_device *chg;
	struct mutex io_lock;
	unsigned int irq_count, latch_errors;
	int history, live, detection;
	int irq_gpio;
	struct sgm_event events[SGM_EVENTS];
	u64 recorded;
	int previous[3];
	unsigned int previous_irq[3];
	u8 seen;
	/* Last DPDM classification; CHARGER_UNKNOWN (0) until detect completes. */
	int ext_type;
	/* K221: detect loop owns REG0E; IRQ capture is deferred while active. */
	bool dpdm_active;
	unsigned int dpdm_irq_skipped;
	unsigned int dpdm_irq_compensated;
	unsigned int dpdm_comp_errors;
	/* K229: fail closed if EN_HIZ restore could not be verified. */
	bool dpdm_hiz_fault;
	struct mutex dpdm_lock;
	struct mutex otg_lock;
	struct wakeup_source *otg_ws;
	/* K295: last successful REG01 bit5 state (guarded by otg_lock), not a request. */
	bool otg_enabled;
	/* K331: OEM 40 s HVDCP/QC post-IRQ work. */
	struct delayed_work hvdcp_work;
	/* K334: distinguish actual I2C writes, new==old skips, failures and queueing. */
	atomic_t hvdcp_writes;
	atomic_t hvdcp_skips;
	atomic_t hvdcp_fails;
	atomic_t hvdcp_queue_ok;
	atomic_t hvdcp_queue_fail;
	/* K340: work executions skipped because the attached source is SDP. */
	atomic_t hvdcp_type_skips;
};

static bool sgm_supported(u8 id)
{
	/* PN=1 is shared by A and D. The alias below is the OEM name. */
	return (id & 0x78) == 0x08;
}

/* SGM41513A/D Table 10. Programmed current, not battery telemetry. */
static int sgm_ichg_ua(u8 reg)
{
	unsigned int n = reg & 0x3f;

	if (n <= 8)
		return 5000 * n;
	if (n <= 15)
		return 40000 + 10000 * (n - 8);
	if (n <= 23)
		return 110000 + 20000 * (n - 15);
	if (n <= 32)
		return 270000 + 30000 * (n - 23);
	if (n <= 48)
		return 540000 + 60000 * (n - 32);
	if (n <= 60)
		return 1500000 + 120000 * (n - 48);
	return 3000000;
}

static int sgm_iin_ua(u8 reg)
{
	return ((reg & 0x1f) + 1) * 100000;
}

static bool sgm_sink(u8 status)
{
	return (status & SGM_PG) && (status >> 5) != 7;
}

static int sgm_source(u8 status)
{
	/* K188: match OEM sgm4154x_enable_chg_type_det jump table at
	 * 0xffffff8009119860 exactly: 0x20 SDP(1), 0x40 CDP(2), 0xa0
	 * NONSTANDARD(3), 0x60/0x80/0xc0 and default (0x00/0xe0) -> 4.
	 * OEM does not gate classification on PG/sink.
	 */
	switch (status & 0xe0) {
	case 0x20:
		return STANDARD_HOST;
	case 0x40:
		return CHARGING_HOST;
	case 0xa0:
		return NONSTANDARD_CHARGER;
	default:
		return STANDARD_CHARGER;
	}
}

static int sgm_usb_type(int type)
{
	switch (type) {
	case STANDARD_HOST:
		return POWER_SUPPLY_USB_TYPE_SDP;
	case CHARGING_HOST:
		return POWER_SUPPLY_USB_TYPE_CDP;
	case STANDARD_CHARGER:
	case NONSTANDARD_CHARGER:
		return POWER_SUPPLY_USB_TYPE_DCP;
	default:
		return POWER_SUPPLY_USB_TYPE_UNKNOWN;
	}
}

static int sgm_phase(u8 status)
{
	return sgm_sink(status) ? (status >> 3) & 3 : 0;
}

static void sgm_record(struct sgm4154x *sgm, u8 reg, int value)
{
	struct sgm_event *e;
	int idx;

	switch (reg) {
	case SGM_STATUS:
		idx = 0;
		break;
	case SGM_VBUS:
		idx = 1;
		break;
	case SGM_IIN:
		idx = 2;
		break;
	case 14:
		/* The existing capture consumes REG0E once. Keep every sample. */
		idx = -1;
		break;
	default:
		return;
	}

	if (idx >= 0) {
		if ((sgm->seen & BIT(idx)) && sgm->previous[idx] == value &&
		    sgm->previous_irq[idx] == sgm->irq_count)
			return;
		sgm->seen |= BIT(idx);
		sgm->previous[idx] = value;
		sgm->previous_irq[idx] = sgm->irq_count;
	}
	e = &sgm->events[sgm->recorded++ % SGM_EVENTS];
	e->ns = ktime_get_boottime_ns();
	e->irq = sgm->irq_count;
	e->reg = reg;
	e->value = value;
}

static int sgm_read_locked(struct sgm4154x *sgm, u8 reg)
{
	int ret = i2c_smbus_read_byte_data(sgm->client, reg);

	sgm_record(sgm, reg, ret);
	if (ret < 0)
		dev_err_ratelimited(&sgm->client->dev,
				    "read %02x failed: %d\n", reg, ret);
	return ret;
}

static int sgm_read(struct sgm4154x *sgm, u8 reg)
{
	int ret;

	mutex_lock(&sgm->io_lock);
	ret = sgm_read_locked(sgm, reg);
	mutex_unlock(&sgm->io_lock);
	return ret;
}

/*
 * REG09 and REG0E are latched. Capture the history before acknowledging
 * the current condition. Do not consume them again on sysfs/PSY reads.
 * Negative values are I/O errors, never evidence of an absent fault.
 *
 * K221: while DPDM detection is running the detect loop owns REG0E, so the
 * IRQ thread must not sample the latches (OEM IRQ thread only queues work).
 * Skipped IRQs are counted and recorded with -EINPROGRESS sentinels.
 * Returns true when the latch registers were actually sampled.
 */
static bool sgm_capture(struct sgm4154x *sgm, bool irq)
{
	bool captured = false;
	int gpio_in = -1, gpio_out = -1, status = -1, vbus = -1;

	if (irq && sgm->irq_gpio >= 0)
		gpio_in = gpio_get_value(sgm->irq_gpio);

	mutex_lock(&sgm->io_lock);
	if (READ_ONCE(sgm->dpdm_active)) {
		if (irq) {
			struct sgm_irq_row *row;

			sgm->irq_count++;
			sgm->dpdm_irq_skipped++;
			row = &sgm->rows[sgm->handled++ % SGM_IRQ_ROWS];
			row->ns = ktime_get_boottime_ns();
			row->irq = sgm->irq_count;
			row->history = -EINPROGRESS;
			row->live = -EINPROGRESS;
			row->detection = -EINPROGRESS;
			row->gpio_in = gpio_in;
			row->gpio_out = -1;
			row->status = -1;
			row->vbus = -1;
		}
		goto out;
	}
	if (!irq && sgm->irq_count)
		goto out;
	if (irq)
		sgm->irq_count++;
	sgm->history = sgm_read_locked(sgm, 9);
	sgm->live = sgm_read_locked(sgm, 9);
	sgm->detection = sgm_read_locked(sgm, 14);
	if (irq) {
		struct sgm_irq_row *row =
			&sgm->rows[sgm->handled++ % SGM_IRQ_ROWS];

		/* K300: sample INT line and live status without clearing latches. */
		status = i2c_smbus_read_byte_data(sgm->client, SGM_STATUS);
		vbus = i2c_smbus_read_byte_data(sgm->client, SGM_VBUS);
		if (sgm->irq_gpio >= 0)
			gpio_out = gpio_get_value(sgm->irq_gpio);
		row->ns = ktime_get_boottime_ns();
		row->irq = sgm->irq_count;
		row->history = sgm->history;
		row->live = sgm->live;
		row->detection = sgm->detection;
		row->gpio_in = gpio_in;
		row->gpio_out = gpio_out;
		row->status = status;
		row->vbus = vbus;
	}
	if (sgm->history < 0 || sgm->live < 0 || sgm->detection < 0)
		sgm->latch_errors++;
	if (sgm->history || sgm->live || sgm->detection)
		dev_info_ratelimited(&sgm->client->dev,
			"irq=%u fault_history=%d fault_live=%d detect=%d\n",
			sgm->irq_count, sgm->history, sgm->live, sgm->detection);
	captured = true;
out:
	mutex_unlock(&sgm->io_lock);
	return captured;
}

/*
 * K229: called with io_lock held while dpdm_active is still true, after the
 * detection loop finished owning REG0E. Replay one latch capture for all
 * IRQs skipped during the detect window. The row keeps the current irq_count
 * (skipped rows already have -EINPROGRESS sentinels with that same count).
 */
static void sgm_dpdm_compensate_locked(struct sgm4154x *sgm,
				      unsigned int skipped)
{
	struct sgm_irq_row *row;
	int history, live, detection;

	history = sgm_read_locked(sgm, 9);
	live = sgm_read_locked(sgm, 9);
	detection = sgm_read_locked(sgm, 14);
	sgm->history = history;
	sgm->live = live;
	sgm->detection = detection;
	if (history < 0 || live < 0 || detection < 0) {
		sgm->dpdm_comp_errors++;
		sgm->latch_errors++;
	}
	row = &sgm->rows[sgm->handled++ % SGM_IRQ_ROWS];
	row->ns = ktime_get_boottime_ns();
	row->irq = sgm->irq_count;
	row->history = history;
	row->live = live;
	row->detection = detection;
	dev_info(&sgm->client->dev,
		 "JD_K229 irq_compensated skipped=%u irq=%u history=%d live=%d detect=%d comp_errors=%u\n",
		 skipped, sgm->irq_count, history, live, detection,
		 sgm->dpdm_comp_errors);
}

static int sgm_enabled(struct charger_device *chg, bool *en)
{
	int reg = sgm_read(charger_get_data(chg), SGM_CTRL);

	if (reg < 0)
		return reg;
	*en = !!(reg & BIT(4));
	return 0;
}

static bool sgm_chip_enabled;

static void sgm_clear_chip_enabled(void *unused)
{
	WRITE_ONCE(sgm_chip_enabled, false);
}

/* OEM sgm4154x_is_chip_enabled @0xffffff8008bef248: cached PN match flag. */
static int sgm_is_chip_enabled(struct charger_device *chg, bool *en)
{
	(void)chg;
	*en = READ_ONCE(sgm_chip_enabled);
	return 0;
}

static int sgm_timer(struct charger_device *chg, bool *en)
{
	int reg = sgm_read(charger_get_data(chg), SGM_TIMER);

	if (reg < 0)
		return reg;
	*en = !!(reg & BIT(3));
	return 0;
}

static int sgm_current(struct charger_device *chg, u32 *ua)
{
	int reg = sgm_read(charger_get_data(chg), SGM_ICHG);

	if (reg < 0)
		return reg;
	*ua = sgm_ichg_ua(reg);
	return 0;
}

/* OEM @0xffffff8008befae0: read REG02 and apply the ODM current table. */
static int sgm_ibus(struct charger_device *chg, u32 *ua)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	int reg = sgm_read(sgm, SGM_ICHG);

	if (reg < 0) {
		dev_err_ratelimited(&sgm->client->dev,
				    "get ibus adc read failed: %d\n", reg);
		return reg;
	}
	*ua = sgm_ichg_ua(reg);
	return 0;
}

/*
 * OEM sgm4154x_do_event @0xffffff8008bef64c: algorithm event 0/1
 * (EVENT_EOC/EVENT_RECHARGE) becomes charger notify 2/3
 * (CHARGER_DEV_NOTIFY_EOC/RECHG).
 */
static int sgm_event(struct charger_device *chg, u32 event, u32 args)
{
	/* OEM do_event @0xffffff8008bef658 returns -EINVAL for NULL chg. */
	if (!chg)
		return -EINVAL;

	switch (event) {
	case 0:
		charger_dev_notify(chg, 2);
		break;
	case 1:
		charger_dev_notify(chg, 3);
		break;
	default:
		break;
	}
	return 0;
}

static int sgm_input(struct charger_device *chg, u32 *ua)
{
	int reg = sgm_read(charger_get_data(chg), SGM_IIN);

	if (reg < 0)
		return reg;
	*ua = sgm_iin_ua(reg);
	return 0;
}

static int sgm_done(struct charger_device *chg, bool *done)
{
	int reg = sgm_read(charger_get_data(chg), SGM_STATUS);

	if (reg < 0)
		return reg;
	*done = sgm_phase(reg) == 3;
	return 0;
}

static int sgm_ext_type(struct charger_device *chg)
{
	struct sgm4154x *sgm = charger_get_data(chg);

	/* Atomic notifier context: never sleep on I2C here. */
	return READ_ONCE(sgm->ext_type);
}

#ifdef CONFIG_JD_P10_CHG_ACTIVE
/* Bench active control: mirror the OEM SGM4154x register semantics. */
#define SGM_MAX_ICHG_UA	3780000
#define SGM_MAX_CV_UV	4624000

static int sgm_update_bits(struct sgm4154x *sgm, u8 reg, u8 mask, u8 val)
{
	int old, new, ret;

	mutex_lock(&sgm->io_lock);
	old = i2c_smbus_read_byte_data(sgm->client, reg);
	if (old < 0) {
		ret = old;
		dev_err_ratelimited(&sgm->client->dev,
				    "update read %02x failed: %d\n", reg, ret);
		goto out;
	}
	new = (old & ~mask) | (val & mask);
	if (new == old) {
		ret = 0;
		goto out;
	}
	ret = i2c_smbus_write_byte_data(sgm->client, reg, new);
	if (ret < 0)
		dev_err_ratelimited(&sgm->client->dev,
				    "update write %02x=%02x failed: %d\n",
				    reg, new, ret);
out:
	mutex_unlock(&sgm->io_lock);
	return ret;
}

/* K334: same RMW as sgm_update_bits, but returns 1 when new == old (no I2C
 * write), 0 when an I2C write succeeded, or a negative errno on failure. */
static int sgm_update_bits_status(struct sgm4154x *sgm, u8 reg, u8 mask, u8 val)
{
	int old, new, ret;

	mutex_lock(&sgm->io_lock);
	old = i2c_smbus_read_byte_data(sgm->client, reg);
	if (old < 0) {
		ret = old;
		dev_err_ratelimited(&sgm->client->dev,
				    "K334: read %02x failed: %d\n", reg, ret);
		goto out;
	}
	new = (old & ~mask) | (val & mask);
	if (new == old) {
		ret = 1;
		goto out;
	}
	ret = i2c_smbus_write_byte_data(sgm->client, reg, new);
	if (ret < 0)
		dev_err_ratelimited(&sgm->client->dev,
				    "K334: write %02x=%02x failed: %d\n",
				    reg, new, ret);
out:
	mutex_unlock(&sgm->io_lock);
	return ret;
}

#ifdef CONFIG_JD_P10_CHG_ACTIVE
/* K331/K334/K340: OEM sgm4154x_chg_type_hvdcp_work @0xffffff8008bef06c.
 * The OEM IRQ thread queues this delayed work on every IRQ with 10000 ticks
 * (40 s at HZ=250). The work writes REG0D[4:1]=4, REG0F[1:0]=2 and
 * REG06[3:0]=5. These are HVDCP/QC VBUS-target/VINDPM-offset writes, not
 * DPDM classification. K340 stock-kernel TWRP evidence: on an SDP source the
 * OEM kernel never executes this work (0 "Set vbus target" lines over 877 s),
 * while K335 queued it every 40 s on SDP and K339 measured an 11-13 s charging
 * interruption. Skip it for STANDARD_HOST (SDP); HVDCP/QC-type sources still
 * run it.
 */
static void sgm_hvdcp_work(struct work_struct *work)
{
	struct sgm4154x *sgm = container_of(to_delayed_work(work),
					    struct sgm4154x, hvdcp_work);
	int st, writes = 0, skips = 0, fails = 0;
	int o0, o1, o2, a0, a1, a2;
	int ext;

	ext = READ_ONCE(sgm->ext_type);
	if (ext == STANDARD_HOST) {
		atomic_inc(&sgm->hvdcp_type_skips);
		dev_info(&sgm->client->dev,
			 "K340: HVDCP work skipped for SDP (ext_type=%d)\n", ext);
		return;
	}

	dev_info(&sgm->client->dev, "K331: HVDCP work: set vbus target 9V\n");
	o0 = sgm_read(sgm, SGM_CHG_DET);
	st = sgm_update_bits_status(sgm, SGM_CHG_DET, 0x1e, 0x04);
	a0 = sgm_read(sgm, SGM_CHG_DET);
	if (st == 0)
		writes++;
	else if (st == 1)
		skips++;
	else {
		fails++;
		dev_warn(&sgm->client->dev,
			 "K334: HVDCP REG0D failed: %d\n", st);
	}
	o1 = sgm_read(sgm, SGM_VINDPM_OS);
	st = sgm_update_bits_status(sgm, SGM_VINDPM_OS, 0x03, 0x02);
	a1 = sgm_read(sgm, SGM_VINDPM_OS);
	if (st == 0)
		writes++;
	else if (st == 1)
		skips++;
	else {
		fails++;
		dev_warn(&sgm->client->dev,
			 "K334: HVDCP REG0F failed: %d\n", st);
	}
	o2 = sgm_read(sgm, SGM_VINDPM);
	st = sgm_update_bits_status(sgm, SGM_VINDPM, 0x0f, 0x05);
	a2 = sgm_read(sgm, SGM_VINDPM);
	if (st == 0)
		writes++;
	else if (st == 1)
		skips++;
	else {
		fails++;
		dev_warn(&sgm->client->dev,
			 "K334: HVDCP REG06 failed: %d\n", st);
	}
	atomic_add(writes, &sgm->hvdcp_writes);
	atomic_add(skips, &sgm->hvdcp_skips);
	atomic_add(fails, &sgm->hvdcp_fails);
	dev_info(&sgm->client->dev,
		 "K335: HVDCP regs r0d=%d->%d r0f=%d->%d r06=%d->%d\n",
		 o0, a0, o1, a1, o2, a2);
	dev_info(&sgm->client->dev,
		 "K334: HVDCP work writes=%d skips=%d fails=%d total_w=%d total_s=%d total_f=%d queue_ok=%d queue_fail=%d\n",
		 writes, skips, fails,
		 atomic_read(&sgm->hvdcp_writes),
		 atomic_read(&sgm->hvdcp_skips),
		 atomic_read(&sgm->hvdcp_fails),
		 atomic_read(&sgm->hvdcp_queue_ok),
		 atomic_read(&sgm->hvdcp_queue_fail));
}

static void sgm_cancel_hvdcp_work(void *data)
{
	struct sgm4154x *sgm = data;

	cancel_delayed_work_sync(&sgm->hvdcp_work);
}
#endif

#define SGM_VERIFY_RETRIES	3
#define SGM_VERIFY_RETRY_MS	5

/*
 * K229: RMW with readback verification and bounded retries. Returns 0 only
 * when the masked bits are confirmed in hardware (including new == old).
 */
static int sgm_update_bits_verified(struct sgm4154x *sgm, u8 reg, u8 mask,
				    u8 val, int retries)
{
	int attempt, old, new, rb, ret = 0;

	for (attempt = 0; attempt < retries; attempt++) {
		mutex_lock(&sgm->io_lock);
		old = i2c_smbus_read_byte_data(sgm->client, reg);
		if (old < 0) {
			ret = old;
		} else {
			new = (old & ~mask) | (val & mask);
			if (new == old) {
				ret = 0;
			} else {
				ret = i2c_smbus_write_byte_data(sgm->client, reg, new);
				if (ret >= 0) {
					rb = i2c_smbus_read_byte_data(sgm->client, reg);
					if (rb < 0)
						ret = rb;
					else if ((rb & mask) != (val & mask))
						ret = -EIO;
					else
						ret = 0;
				}
			}
		}
		mutex_unlock(&sgm->io_lock);
		if (!ret)
			return 0;
		dev_err_ratelimited(&sgm->client->dev,
				    "K229 verify %02x mask=%02x val=%02x attempt %d/%d failed: %d\n",
				    reg, mask, val, attempt + 1, retries, ret);
		if (attempt + 1 < retries)
			msleep(SGM_VERIFY_RETRY_MS);
	}
	return ret;
}

/* Mirror OEM sgm4154x_enable_chg_type_det: clear REG0D bits 1..4,
 * retrigger DPDM through REG07 bit7, wait for REG0E bit7 with VBUS good
 * (up to 11 rounds), then classify REG08.
 */
static int sgm_dpdm_detect(struct sgm4154x *sgm)
{
	int i, ret = 0, reg08 = -1, reg0e = -1, vbus = -1;
	int rounds = 0;
	unsigned int skipped = 0;
	bool hiz_restore = false, done = false;
	const char *reason = "ok";
	int reg00, type = -1;

	/* K221: serialize detection and keep the IRQ thread from consuming
	 * REG0E while this loop owns the latch. OEM sgm4154x_irq_handler_thread
	 * @0xffffff8008bef120 only queues delayed work and never reads REG0E,
	 * so its detect loop exits on DPDM_STAT bit7 at round 1 or 2. Our
	 * immediate sgm_capture() consumed bit7 every round (K188 logs).
	 * K229: clear the cached type for the whole window; only a completed
	 * valid detection with VBUS good and verified Hi-Z restore commits.
	 */
	mutex_lock(&sgm->dpdm_lock);
	WRITE_ONCE(sgm->ext_type, CHARGER_UNKNOWN);
#ifdef CONFIG_JD_P10_USB_CHRDET
	/* K222: gate the real BC1.2 detection, not the USB_TYPE getter. */
	jd_p10_bc11_ready_gate();
#endif
	mutex_lock(&sgm->io_lock);
	sgm->dpdm_irq_skipped = 0;
	WRITE_ONCE(sgm->dpdm_active, true);
	mutex_unlock(&sgm->io_lock);

	/* K188: OEM brackets DPDM detection with Charger_Detect_Init/Release
	 * (sets USB PHY RG_USB20_BC11_SW_EN while SGM4154x runs BC1.2 DPDM).
	 * Without it REG0E DPDM_STAT bit7 never asserts on JD_P10.
	 */
	Charger_Detect_Init();
	/* K226: K216's probe disable sets EN_HIZ=1 and CHG_CONFIG=0. With
	 * EN_HIZ set, SGM4154x status/DPDM registers read back as zero
	 * (K225 dmesg: reg08=00 reg0a=00 reg0e=00 for all 11 rounds), so
	 * detection fell through to the default DCP bucket. Temporarily
	 * leave Hi-Z for the detection loop only; CHG_CONFIG stays 0, so
	 * charging remains disabled until mtk_charger_plug_in(), and the
	 * original EN_HIZ setting is restored before returning.
	 * K229: clear/restore use readback-verified retries; restore failure
	 * sets dpdm_hiz_fault and forces CHG_CONFIG off (fail closed).
	 */
	reg00 = sgm_read(sgm, SGM_IIN);
	if (reg00 < 0) {
		ret = reg00;
		reason = "reg00_read";
		goto out;
	}
	if (reg00 & BIT(7)) {
		hiz_restore = true;
		ret = sgm_update_bits_verified(sgm, SGM_IIN, BIT(7), 0,
					       SGM_VERIFY_RETRIES);
		if (ret) {
			reason = "clear_hiz";
			goto out;
		}
		pr_info("JD_K229 exit_hiz reg00=%02x\n", reg00);
	} else {
		pr_info("JD_K229 hiz_already_clear reg00=%02x\n", reg00);
	}
	ret = sgm_update_bits(sgm, SGM_CHG_DET, 0x1e, 0);
	if (ret) {
		reason = "clear_dpdmin";
		goto out;
	}
	for (i = 0; i < 11; i++) {
		msleep(80);
		ret = sgm_update_bits(sgm, SGM_DPDM_CTRL, 0x80, 0x80);
		if (ret) {
			reason = "trigger";
			goto out;
		}
		msleep(20);
		reg0e = sgm_read(sgm, SGM_DPDM_STAT);
		if (reg0e < 0) {
			ret = reg0e;
			reason = "reg0e_io";
			goto out;
		}
		reg08 = sgm_read(sgm, SGM_STATUS);
		if (reg08 < 0) {
			ret = reg08;
			reason = "reg08_io";
			goto out;
		}
		vbus = sgm_read(sgm, SGM_VBUS);
		if (vbus < 0) {
			ret = vbus;
			reason = "vbus_io";
			goto out;
		}
		rounds = i + 1;
		dev_info(&sgm->client->dev,
			 "K229 sgm4154x_enable_chg_type_det: count_max=%d,iidet_bit=%d,dpdm_status =%d reg0e=%02x reg08=%02x vbus=%02x\n",
			 i + 1, 1, !!(reg0e & 0x80), reg0e, reg08, vbus);
		if (!(vbus & SGM_VBUS_GD)) {
			reason = "vbus_lost";
			ret = -ENODEV;
			break;
		}
		if (reg0e & 0x80) {
			done = true;
			break;
		}
	}
	if (!done) {
		if (ret >= 0) {
			reason = "timeout";
			ret = -ETIMEDOUT;
		}
		goto out;
	}
	/* K318: OEM sgm4154x_enable_chg_type_det jump table at
	 * 0xffffff8009119860 maps REG08[7:5] 0x20->SDP, 0x40->CDP,
	 * 0xa0->NONSTANDARD, and 0x00/0x60/0x80/0xc0/0xe0->STANDARD_CHARGER.
	 * K229 rejected the default bucket, leaving REG08=0xdc (0xc0 class)
	 * UNKNOWN on JD_P10. Keep K229 timeout/VBUS/Hi-Z fail-closed guards.
	 */
	type = sgm_source(reg08);
out:
	if (ret < 0) {
		type = -1;
		WRITE_ONCE(sgm->ext_type, CHARGER_UNKNOWN);
	}
	if (hiz_restore) {
		int hret = sgm_update_bits_verified(sgm, SGM_IIN, BIT(7), BIT(7),
						    SGM_VERIFY_RETRIES);
		if (hret) {
			int cret;
			dev_err(&sgm->client->dev,
				"K229 failed to restore EN_HIZ: %d\n", hret);
			WRITE_ONCE(sgm->dpdm_hiz_fault, true);
			cret = sgm_update_bits(sgm, SGM_CTRL, BIT(4), 0);
			if (cret)
				dev_err(&sgm->client->dev,
					"K229 fail-safe CHG_CONFIG off failed: %d\n",
					cret);
			if (ret >= 0) {
				ret = hret;
				reason = "restore_hiz";
			}
		} else {
			WRITE_ONCE(sgm->dpdm_hiz_fault, false);
			pr_info("JD_K229 restore_hiz ok\n");
		}
	}
	if (ret >= 0 && type > 0) {
		WRITE_ONCE(sgm->ext_type, type);
		ret = type;
	} else if (type > 0) {
		WRITE_ONCE(sgm->ext_type, CHARGER_UNKNOWN);
	}
	Charger_Detect_Release();
	mutex_lock(&sgm->io_lock);
	skipped = sgm->dpdm_irq_skipped;
	if (skipped > 0) {
		sgm_dpdm_compensate_locked(sgm, skipped);
		sgm->dpdm_irq_skipped = 0;
		sgm->dpdm_irq_compensated++;
	}
	WRITE_ONCE(sgm->dpdm_active, false);
	mutex_unlock(&sgm->io_lock);
	if (ret < 0)
		dev_warn(&sgm->client->dev,
			 "K229 dpdm failed ret=%d reason=%s rounds=%d skipped=%u compensated=%u comp_errors=%u hiz_fault=%d\n",
			 ret, reason, rounds, skipped, sgm->dpdm_irq_compensated,
			 sgm->dpdm_comp_errors, READ_ONCE(sgm->dpdm_hiz_fault));
	else
		dev_info(&sgm->client->dev,
			 "K229 dpdm result=%d rounds=%d skipped=%u compensated=%u hiz_fault=%d\n",
			 ret, rounds, skipped, sgm->dpdm_irq_compensated,
			 READ_ONCE(sgm->dpdm_hiz_fault));
	mutex_unlock(&sgm->dpdm_lock);
	return ret;
}

static int sgm_enable_chg_type_det(struct charger_device *chg, bool en)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	int ret;

	if (!en) {
		/* K222: serialize with an in-flight gate/DPDM detection so a detach
		 * cannot be overwritten by the completing detection.
		 */
		mutex_lock(&sgm->dpdm_lock);
		WRITE_ONCE(sgm->ext_type, CHARGER_UNKNOWN);
		mutex_unlock(&sgm->dpdm_lock);
		pr_info("JD_K142F detach ext_type=UNKNOWN\n");
		return 0;
	}
	ret = sgm_dpdm_detect(sgm);
	if (ret < 0) {
		pr_warn("JD_K142F attach dpdm ret=%d\n", ret);
		return ret;
	}
	pr_info("JD_K142F attach type=%d\n", ret);
	return 0;
}

static u8 sgm_ichg_code(u32 ua)
{
	if (ua > SGM_MAX_ICHG_UA)
		ua = SGM_MAX_ICHG_UA;
	if (ua <= 40000)
		return ua / 5000;
	if (ua <= 110000)
		return 8 + (ua - 40000) / 10000;
	if (ua <= 270000)
		return 15 + (ua - 110000) / 20000;
	if (ua <= 540000)
		return 23 + (ua - 270000) / 30000;
	if (ua <= 1500000)
		return 32 + (ua - 540000) / 60000;
	if (ua <= 2940000)
		return 48 + (ua - 1500000) / 120000;
	return 61;
}

static int sgm_set_charging_current(struct charger_device *chg, u32 ua)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	u8 code = sgm_ichg_code(ua);
	int ret;

	ret = sgm_update_bits(sgm, SGM_ICHG, 0x3f, code);
	if (!ret)
		dev_info_ratelimited(&sgm->client->dev,
				     "set ichg uA=%u code=%u\n", ua, code);
	return ret;
}

static int sgm_set_input_current(struct charger_device *chg, u32 ua)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	u8 idx;
	int ret;

	if (ua < 100000 || ua > 3200000)
		return -EINVAL;
	idx = (ua - 100000) / 100000;
	/* K229: REG00 writers serialize with the detection window. */
	mutex_lock(&sgm->dpdm_lock);
	ret = sgm_update_bits(sgm, SGM_IIN, 0x1f, idx);
	mutex_unlock(&sgm->dpdm_lock);
	if (!ret)
		dev_info_ratelimited(&sgm->client->dev,
				     "set iindpm uA=%u idx=%u\n", ua, idx);
	return ret;
}

static int sgm_set_constant_voltage(struct charger_device *chg, u32 uv)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	u8 code;
	int ret;

	if (uv > SGM_MAX_CV_UV)
		uv = SGM_MAX_CV_UV;
	if (uv < 3856000)
		code = 0;
	else
		code = ((uv - 3856000) / 32000) << 3;
	ret = sgm_update_bits(sgm, SGM_VREG, 0xf8, code);
	if (!ret)
		dev_info_ratelimited(&sgm->client->dev,
				     "set vreg uV=%u code=%02x\n", uv, code);
	return ret;
}

static int sgm_get_constant_voltage(struct charger_device *chg, u32 *uv)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	int reg = sgm_read(sgm, SGM_VREG);
	u8 code;

	if (reg < 0)
		return reg;
	code = (reg >> 3) & 0x1f;
	if (code == 0xf)
		*uv = 4352000;
	else if ((reg & 0xff) <= 0xc7)
		*uv = 3856000 + code * 32000;
	else
		*uv = 0;
	return 0;
}

static int sgm_set_mivr(struct charger_device *chg, u32 uv)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	u32 base, use = uv;
	u8 os, idx;
	int ret;

	if (uv < 3900000 || uv > 12000000)
		return -EINVAL;
	if (uv < 5900000) {
		os = 0;
		base = 3900000;
		use = 4200000;
	} else if (uv < 7500000) {
		os = 1;
		base = 5900000;
	} else if (uv < 10500000) {
		os = 2;
		base = 7500000;
	} else {
		os = 3;
		base = 10500000;
	}
	idx = (use - base) / 100000;
	ret = sgm_update_bits(sgm, SGM_VINDPM_OS, 0x03, os);
	if (ret)
		return ret;
	ret = sgm_update_bits(sgm, SGM_VINDPM, 0x0f, idx);
	if (!ret)
		dev_info_ratelimited(&sgm->client->dev,
				     "set mivr uV=%u os=%u code=%u\n", uv, os, idx);
	return ret;
}

static int sgm_enable(struct charger_device *chg, bool en)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	int ret;

	mutex_lock(&sgm->dpdm_lock);
	if (en && READ_ONCE(sgm->dpdm_hiz_fault)) {
		dev_err_ratelimited(&sgm->client->dev,
				    "K229 charging enable refused: EN_HIZ restore fault\n");
		mutex_unlock(&sgm->dpdm_lock);
		return -EIO;
	}
	ret = sgm_update_bits(sgm, SGM_CTRL, BIT(4), en ? BIT(4) : 0);
	if (ret) {
		mutex_unlock(&sgm->dpdm_lock);
		return ret;
	}
	ret = sgm_update_bits(sgm, SGM_IIN, BIT(7), en ? 0 : BIT(7));
	mutex_unlock(&sgm->dpdm_lock);
	if (!ret)
		dev_info_ratelimited(&sgm->client->dev,
				     "charge %s\n", en ? "enabled" : "disabled");
	return ret;
}

static int sgm_kick_wdt(struct charger_device *chg)
{
	return sgm_update_bits(charger_get_data(chg), SGM_CTRL, BIT(6), BIT(6));
}

static int sgm_enable_safety_timer(struct charger_device *chg, bool en)
{
	return sgm_update_bits(charger_get_data(chg), SGM_TIMER, BIT(3),
			       en ? BIT(3) : 0);
}

static int sgm_enable_otg(struct charger_device *chg, bool en)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	int ret;

	/* K295: serialize with the sgm_dump_registers guard and only record
	 * otg_enabled + touch the wakelock after the REG01 bit5 write succeeds.
	 * The OEM sequence (flag first, then unconditional wake) is intentionally
	 * not copied: its flag is a request bit, not evidence of hardware state.
	 */
	mutex_lock(&sgm->otg_lock);
	ret = sgm_update_bits(sgm, SGM_CTRL, BIT(5), en ? BIT(5) : 0);
	if (!ret) {
		WRITE_ONCE(sgm->otg_enabled, !!en);
		if (sgm->otg_ws) {
			if (en)
				__pm_stay_awake(sgm->otg_ws);
			else
				__pm_relax(sgm->otg_ws);
		}
		dev_info_ratelimited(&sgm->client->dev, "otg %s\n",
				     en ? "enabled" : "disabled");
	} else {
		dev_err_ratelimited(&sgm->client->dev,
				    "K295 otg %s write failed: %d\n",
				    en ? "enable" : "disable", ret);
	}
	mutex_unlock(&sgm->otg_lock);
	return ret;
}

static int sgm_set_boost_current_limit(struct charger_device *chg, u32 uA)
{
	struct sgm4154x *sgm = charger_get_data(chg);

	/* OEM @0xffffff8008bef928: REG02 bit7, 500 mA or 1200 mA. */
	switch (uA) {
	case 500000:
		return sgm_update_bits(sgm, SGM_ICHG, BIT(7), 0);
	case 1200000:
		return sgm_update_bits(sgm, SGM_ICHG, BIT(7), BIT(7));
	default:
		/* OEM @0xffffff8008bef928 returns 0 and writes nothing. */
		return 0;
	}
}

/* OEM sgm4154x_en_pe_current_partern @0xffffff8008bef6b4.
 * K197: OEM ignores the first REG01 (SGM_CTRL) write return; we propagate it.
 * OEM also returns immediately (no 2.5 s delay) when REG0D BIT(7) fails.
 */
static int sgm_send_ta_current_pattern(struct charger_device *chg, bool is_inc)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	int ret;

	ret = sgm_update_bits(sgm, SGM_CTRL, BIT(4), BIT(4));
	if (ret < 0) {
		dev_err_ratelimited(&sgm->client->dev,
			"PE+ pattern REG01 init failed: %d\n", ret);
		return ret;
	}
	ret = sgm_update_bits(sgm, SGM_CHG_DET, BIT(7), BIT(7));
	if (ret < 0) {
		dev_err_ratelimited(&sgm->client->dev,
			"PE+ pattern REG0D init failed: %d\n", ret);
		return ret;
	}
#ifdef CONFIG_JD_P10_CHG_DIAG
	{
		int rb = sgm_read(sgm, SGM_CHG_DET);
		dev_info(&sgm->client->dev, "K192 PE+ step1 REG0D=%02x\n", rb);
	}
#endif
	if (is_inc)
		ret = sgm_update_bits(sgm, SGM_CHG_DET, BIT(6), BIT(6));
	else
		ret = sgm_update_bits(sgm, SGM_CHG_DET, BIT(5), BIT(5));
	if (ret < 0) {
		dev_err_ratelimited(&sgm->client->dev,
			"PE+ pattern REG0D step2 inc=%d failed: %d\n", is_inc, ret);
	}
#ifdef CONFIG_JD_P10_CHG_DIAG
	if (ret >= 0) {
		int rb = sgm_read(sgm, SGM_CHG_DET);
		dev_info(&sgm->client->dev,
			 "K192 PE+ step2 inc=%d REG0D=%02x\n", is_inc, rb);
	}
#endif
	msleep(2500);
	return ret;
}

/* OEM sgm4154x_set_ta20_reset @0xffffff8008bef758.
 * OEM holds sgm->io_lock only around the REG00 read and calls update_bits
 * twice; on read failure OEM logs then still clears/rewrites (bug). K197
 * returns on read failure, checks the clear write, checks the restore write,
 * and reads REG00 back to verify the saved IIN limit bits were restored.
 */
static int __sgm_reset_ta(struct sgm4154x *sgm)
{
	int reg, ret;

	reg = sgm_read(sgm, SGM_IIN);
	if (reg < 0) {
		dev_err_ratelimited(&sgm->client->dev,
			"TA20 reset read REG00 failed: %d\n", reg);
		return reg;
	}
	ret = sgm_update_bits(sgm, SGM_IIN, 0x1f, 0);
	if (ret < 0) {
		dev_err_ratelimited(&sgm->client->dev,
			"TA20 reset clear REG00 failed: %d (saved=%02x)\n", ret, reg);
		return ret;
	}
#ifdef CONFIG_JD_P10_CHG_DIAG
	{
		int rb = sgm_read(sgm, SGM_IIN);
		dev_info(&sgm->client->dev, "K192 TA20 step1 REG00=%02x\n", rb);
	}
#endif
	msleep(300);
	ret = sgm_update_bits(sgm, SGM_IIN, 0x1f, reg);
#ifdef CONFIG_JD_P10_CHG_DIAG
	{
		int rb = sgm_read(sgm, SGM_IIN);
		dev_info(&sgm->client->dev, "K192 TA20 step2 REG00=%02x\n", rb);
	}
#endif
	if (ret < 0) {
		dev_err_ratelimited(&sgm->client->dev,
			"TA20 reset restore REG00 failed: %d (saved=%02x)\n", ret, reg);
		return ret;
	}
	ret = sgm_read(sgm, SGM_IIN);
	if (ret < 0) {
		dev_err_ratelimited(&sgm->client->dev,
			"TA20 reset verify read REG00 failed: %d\n", ret);
		return ret;
	}
	if ((ret & 0x1f) != (reg & 0x1f)) {
		dev_err_ratelimited(&sgm->client->dev,
			"TA20 reset restore verify failed: REG00=%02x saved=%02x\n",
			ret, reg);
		return -EIO;
	}
	return 0;
}

static int sgm_reset_ta(struct charger_device *chg)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	int ret;

	/* K229: serialize REG00 RMW with the detection window. */
	mutex_lock(&sgm->dpdm_lock);
	ret = __sgm_reset_ta(sgm);
	mutex_unlock(&sgm->dpdm_lock);
	return ret;
}

/* OEM sgm4154x_dump_register @0xffffff8008bef99c: read-only 16-reg dump. */
static int sgm_dump_registers(struct charger_device *chg)
{
	struct sgm4154x *sgm = charger_get_data(chg);
	u8 vals[16];
	int i, val, failed = 0, rc;

	memset(vals, 0, sizeof(vals));
	for (i = 0; i < 16; i++) {
		val = sgm_read(sgm, i);
		if (val < 0) {
			dev_err(&sgm->client->dev,
				"dump reg%02x read failed: %d\n", i, val);
			failed = 1;
		} else {
			vals[i] = val;
		}
		/* OEM @0xffffff8008befa38..fa68: after REG08, if its value is
		 * >= 0xE0 while our OTG flag is clear, clear REG01 bit5
		 * (defensive against a stale OTG enable bit). K295: serialized
		 * against sgm_enable_otg and the write error is propagated.
		 */
		if (i == 8 && vals[i] >= 0xe0) {
			mutex_lock(&sgm->otg_lock);
			if (!READ_ONCE(sgm->otg_enabled)) {
				rc = sgm_update_bits(sgm, SGM_CTRL, BIT(5), 0);
				if (rc) {
					dev_err(&sgm->client->dev,
						"K295 dump OTG guard write failed: %d\n", rc);
					failed = 1;
				}
			}
			mutex_unlock(&sgm->otg_lock);
		}
	}
	dev_info(&sgm->client->dev, "regs %*ph\n", 16, vals);
	return failed;
}

static int sgm_charge_init(struct sgm4154x *sgm)
{
	int ret;

	/* K317/K329: follow the OEM probe write sequence. The dynamic OEM
	 * probe values are fixed here to the OEM probe defaults (ICHG 2.04 A
	 * request -> code 0x34, VREG 4208 mV, IIN 2.4 A); the charger
	 * framework later programs the active policy.
	 */
	mutex_lock(&sgm->dpdm_lock);
	ret = sgm_update_bits(sgm, SGM_TIMER, 0x30, 0);
	if (!ret)
		ret = sgm_update_bits(sgm, SGM_ICHG, 0x3f, 0x34);
	if (!ret)
		ret = sgm_update_bits(sgm, SGM_PRE_TERM, 0xf0, 0xd0);
	if (!ret)
		ret = sgm_update_bits(sgm, SGM_VREG, 0xf8, 0x58);
	if (!ret)
		ret = sgm_update_bits(sgm, SGM_PRE_TERM, 0x0f, 0x0d);
	if (!ret)
		/* K329: OEM probe [sgm+0xf4] = 0x249f00 (2.4 A) -> REG00 0x17. */
		ret = sgm_update_bits(sgm, SGM_IIN, 0x1f, 0x17);
	if (!ret)
		ret = sgm_update_bits(sgm, SGM_VINDPM, 0xc0, 0xc0);
	if (!ret)
		ret = sgm_update_bits(sgm, SGM_VREG, 0x01, 0x01);
	if (!ret)
		/* K301: mask only the IINDPM DPM event pulse in REG0A bit0;
		 * hardware input-current regulation (IINDPM) is unchanged. */
		ret = sgm_update_bits_verified(sgm, SGM_VBUS,
					       SGM_IINDPM_INT_MASK,
					       SGM_IINDPM_INT_MASK,
					       SGM_VERIFY_RETRIES);
	mutex_unlock(&sgm->dpdm_lock);
	if (ret)
		dev_err(&sgm->client->dev, "active charge init failed: %d\n", ret);
	else {
		int iin = sgm_read(sgm, SGM_IIN);

		dev_info(&sgm->client->dev,
			 "K317: OEM probe init sequence applied (ICHG 2.04A/VREG 4208mV defaults)\n");
		dev_info(&sgm->client->dev,
			 "K329: OEM probe IIN 2.4A (REG00=0x%02x)\n",
			 iin < 0 ? 0xff : iin);
		dev_info(&sgm->client->dev,
			 "K301: IINDPM DPM nINT pulse masked (REG0A bit0=1)\n");
	}
	return ret;
}
#endif

static const struct charger_ops sgm_ops = {
	.is_enabled = sgm_enabled,
	.is_chip_enabled = sgm_is_chip_enabled,
	.is_safety_timer_enabled = sgm_timer,
	.get_charging_current = sgm_current,
	.get_vbus_adc = sgm_get_constant_voltage,
	.get_ibus_adc = sgm_ibus,
	.get_input_current = sgm_input,
	.is_charging_done = sgm_done,
	.event = sgm_event,
	.get_ext_chgtyp = sgm_ext_type,
	.dump_registers = sgm_dump_registers,
#ifdef CONFIG_JD_P10_CHG_ACTIVE
	.send_ta_current_pattern = sgm_send_ta_current_pattern,
	.reset_ta = sgm_reset_ta,
	.enable_chg_type_det = sgm_enable_chg_type_det,
	.enable = sgm_enable,
	.set_charging_current = sgm_set_charging_current,
	.set_constant_voltage = sgm_set_constant_voltage,
	.get_constant_voltage = sgm_get_constant_voltage,
	.set_input_current = sgm_set_input_current,
	.set_mivr = sgm_set_mivr,
	.kick_wdt = sgm_kick_wdt,
	.enable_safety_timer = sgm_enable_safety_timer,
	.enable_otg = sgm_enable_otg,
	.set_boost_current_limit = sgm_set_boost_current_limit,
#endif
};

static const struct charger_properties sgm_props = {
	.alias_name = "sgm41513A",
};

static enum power_supply_usb_type sgm_usb_types[] = {
	POWER_SUPPLY_USB_TYPE_UNKNOWN, POWER_SUPPLY_USB_TYPE_SDP,
	POWER_SUPPLY_USB_TYPE_CDP, POWER_SUPPLY_USB_TYPE_DCP,
};

static enum power_supply_property sgm_properties[] = {
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_USB_TYPE,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
};

static int sgm_get_property(struct power_supply *psy,
			    enum power_supply_property prop,
			    union power_supply_propval *val)
{
	struct sgm4154x *sgm = power_supply_get_drvdata(psy);
	int reg, phase;

	switch (prop) {
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = sgm_props.alias_name;
		return 0;
	case POWER_SUPPLY_PROP_USB_TYPE:
		/* K222: cached classification only; never sleeps or consumes a gate. */
		val->intval = sgm_usb_type(READ_ONCE(sgm->ext_type));
		return 0;
	case POWER_SUPPLY_PROP_PRESENT:
		reg = sgm_read(sgm, SGM_VBUS);
		if (reg < 0)
			return reg;
		val->intval = !!(reg & SGM_VBUS_GD);
		return 0;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		if (prop == POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT) {
			reg = sgm_read(sgm, SGM_IIN);
			if (reg >= 0)
				val->intval = sgm_iin_ua(reg);
		} else {
			reg = sgm_read(sgm, SGM_ICHG);
			if (reg >= 0)
				val->intval = sgm_ichg_ua(reg);
		}
		return reg < 0 ? reg : 0;
	case POWER_SUPPLY_PROP_ONLINE:
	case POWER_SUPPLY_PROP_STATUS:
	case POWER_SUPPLY_PROP_CHARGE_TYPE:
		reg = sgm_read(sgm, SGM_STATUS);
		if (reg < 0)
			return reg;
		phase = sgm_phase(reg);
		if (prop == POWER_SUPPLY_PROP_ONLINE)
			val->intval = sgm_sink(reg);
		else if (prop == POWER_SUPPLY_PROP_CHARGE_TYPE)
			val->intval = phase == 1 ? POWER_SUPPLY_CHARGE_TYPE_TRICKLE :
				phase == 2 ? POWER_SUPPLY_CHARGE_TYPE_FAST :
				POWER_SUPPLY_CHARGE_TYPE_NONE;
		else
			val->intval = phase == 3 ? POWER_SUPPLY_STATUS_FULL :
				phase ? POWER_SUPPLY_STATUS_CHARGING :
				POWER_SUPPLY_STATUS_NOT_CHARGING;
		return 0;
	default:
		return -EINVAL;
	}
}

static const struct power_supply_desc sgm_desc = {
	.name = "sgm4154x-charger",
	.type = POWER_SUPPLY_TYPE_USB,
	.properties = sgm_properties,
	.num_properties = ARRAY_SIZE(sgm_properties),
	.usb_types = sgm_usb_types,
	.num_usb_types = ARRAY_SIZE(sgm_usb_types),
	.get_property = sgm_get_property,
};

/*
 * One on-demand sample for comparison with the OEM monitor. No REG09
 * (latched faults), polling worker, GPIO change or charger policy writes.
 * Reject a transition seen across the two status samples.
 */
static int sgm_sample(struct sgm4154x *sgm, u8 *data)
{
	static const u8 regs[] = { 8, 10, 0, 1, 2, 3, 4, 5, 6, 10, 8 };
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(regs); i++) {
		ret = sgm_read(sgm, regs[i]);
		if (ret < 0)
			return ret;
		data[i] = ret;
	}
	if (data[0] != data[10] || data[1] != data[9])
		return -EAGAIN;
	return 0;
}

static ssize_t p0_snapshot_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct sgm4154x *sgm = dev_get_drvdata(dev);
	u8 d[11];
	unsigned int seq;
	int ret;

	mutex_lock(&sgm->io_lock);
	seq = sgm->irq_count;
	mutex_unlock(&sgm->io_lock);
	ret = sgm_sample(sgm, d);
	if (ret)
		return ret;
	mutex_lock(&sgm->io_lock);
	if (seq != sgm->irq_count) {
		mutex_unlock(&sgm->io_lock);
		return -EAGAIN;
	}
	ret = scnprintf(buf, PAGE_SIZE,
		"00=%02x 01=%02x 02=%02x 03=%02x 04=%02x 05=%02x 06=%02x "
		"08=%02x 0a=%02x irq=%u errors=%u history=%d live=%d det=%d\n",
		d[2], d[3], d[4], d[5], d[6], d[7], d[8], d[0], d[1],
		seq, sgm->latch_errors, sgm->history, sgm->live, sgm->detection);
	mutex_unlock(&sgm->io_lock);
	return ret;
}
static DEVICE_ATTR_RO(p0_snapshot);

static ssize_t p0_ibus_show(struct device *dev,
			    struct device_attribute *attr, char *buf)
{
	struct sgm4154x *sgm = dev_get_drvdata(dev);
	u32 ua = 0;
	int ret;

	if (!sgm->chg)
		return -ENODEV;
	ret = charger_dev_get_ibus(sgm->chg, &ua);
	if (ret)
		return scnprintf(buf, PAGE_SIZE, "err=%d\n", ret);
	return scnprintf(buf, PAGE_SIZE, "ibus=%u\n", ua);
}
static DEVICE_ATTR_RO(p0_ibus);

#ifdef CONFIG_JD_P10_CHG_DIAG
static ssize_t p0_ctrl_store(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct sgm4154x *sgm = dev_get_drvdata(dev);
	char cmd[16];
	unsigned long val = 0;
	int ret;

	if (!sgm->chg)
		return -ENODEV;
	if (sscanf(buf, "%15s %lu", cmd, &val) < 1)
		return -EINVAL;
	if (!strcmp(cmd, "iin"))
		ret = sgm_set_input_current(sgm->chg, val);
	else if (!strcmp(cmd, "ichg"))
		ret = sgm_set_charging_current(sgm->chg, val);
	else if (!strcmp(cmd, "cv"))
		ret = sgm_set_constant_voltage(sgm->chg, val);
	else if (!strcmp(cmd, "mivr"))
		ret = sgm_set_mivr(sgm->chg, val);
	else if (!strcmp(cmd, "en"))
		ret = sgm_enable(sgm->chg, !!val);
	else if (!strcmp(cmd, "timer"))
		ret = sgm_enable_safety_timer(sgm->chg, !!val);
	else if (!strcmp(cmd, "wdt"))
		ret = sgm_kick_wdt(sgm->chg);
	else if (!strcmp(cmd, "boost"))
		ret = sgm_set_boost_current_limit(sgm->chg, val);
	else if (!strcmp(cmd, "pe"))
		ret = sgm_send_ta_current_pattern(sgm->chg, !!val);
	else if (!strcmp(cmd, "ta20"))
		ret = sgm_reset_ta(sgm->chg);
	else if (!strcmp(cmd, "dump"))
		ret = sgm_dump_registers(sgm->chg);
	else
		return -EINVAL;
	dev_info(&sgm->client->dev, "K158 p0_ctrl %s %lu -> %d\n",
		 cmd, val, ret);
	return ret < 0 ? ret : count;
}

static ssize_t p0_state_show(struct device *dev,
			     struct device_attribute *attr, char *buf)
{
	struct sgm4154x *sgm = dev_get_drvdata(dev);
	bool chip = false, en = false, timer = false, done = false;
	u32 iin = 0, ichg = 0, cv = 0, ibus = 0;
	int r_chip = -ENODEV, r_en = -ENODEV, r_timer = -ENODEV;
	int r_done = -ENODEV, r_iin = -ENODEV, r_ichg = -ENODEV;
	int r_cv = -ENODEV, r_ibus = -ENODEV;

	if (sgm->chg) {
		r_chip = sgm_is_chip_enabled(sgm->chg, &chip);
		r_en = sgm_enabled(sgm->chg, &en);
		r_timer = sgm_timer(sgm->chg, &timer);
		r_done = sgm_done(sgm->chg, &done);
		r_iin = sgm_input(sgm->chg, &iin);
		r_ichg = sgm_current(sgm->chg, &ichg);
		r_cv = sgm_get_constant_voltage(sgm->chg, &cv);
		r_ibus = sgm_ibus(sgm->chg, &ibus);
	}
	return scnprintf(buf, PAGE_SIZE,
		"chip=%d(%d) en=%d(%d) timer=%d(%d) done=%d(%d) iin=%u(%d) ichg=%u(%d) cv=%u(%d) ibus=%u(%d)\n",
		chip, r_chip, en, r_en, timer, r_timer, done, r_done,
		iin, r_iin, ichg, r_ichg, cv, r_cv, ibus, r_ibus);
}
static DEVICE_ATTR(p0_ctrl, 0200, NULL, p0_ctrl_store);
static DEVICE_ATTR_RO(p0_state);
#endif

/* Header = total kept. Rows = boottime_ns irq register_hex result_decimal. */
static ssize_t p0_history_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	struct sgm4154x *sgm = dev_get_drvdata(dev);
	const struct sgm_event *e;
	u64 first, total;
	unsigned int i, kept;
	ssize_t n;

	/* Longest row is 47 bytes, header is at most 24. */
	BUILD_BUG_ON(24 + SGM_EVENTS * 48 > PAGE_SIZE);
	mutex_lock(&sgm->io_lock);
	total = sgm->recorded;
	kept = min_t(u64, total, SGM_EVENTS);
	first = total - kept;
	n = scnprintf(buf, PAGE_SIZE, "%llu %u\n", total, kept);
	for (i = 0; i < kept; i++) {
		e = &sgm->events[(first + i) % SGM_EVENTS];
		n += scnprintf(buf + n, PAGE_SIZE - n, "%llu %u %02x %d\n",
			       e->ns, e->irq, e->reg, e->value);
	}
	mutex_unlock(&sgm->io_lock);
	return n;
}
static DEVICE_ATTR(p0_history, 0400, p0_history_show, NULL);

/* End of latch reads, IRQ number, REG09 twice and REG0E. Signed decimal.
 * K221: DPDM-active IRQ rows use -EINPROGRESS sentinels (capture deferred).
 */
static ssize_t p0_irqs_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	struct sgm4154x *sgm = dev_get_drvdata(dev);
	const struct sgm_irq_row *e;
	u64 first, total;
	unsigned int i, kept;
	ssize_t n;

	/* Longest row is at most 78 bytes, header is at most 24. */
	BUILD_BUG_ON(24 + SGM_IRQ_ROWS * 78 > PAGE_SIZE);
	mutex_lock(&sgm->io_lock);
	total = sgm->handled;
	kept = min_t(u64, total, SGM_IRQ_ROWS);
	first = total - kept;
	n = scnprintf(buf, PAGE_SIZE, "%llu %u\n", total, kept);
	for (i = 0; i < kept; i++) {
		e = &sgm->rows[(first + i) % SGM_IRQ_ROWS];
		n += scnprintf(buf + n, PAGE_SIZE - n,
			       "%llu %u %d %d %d %d%d %02x%02x\n",
			       e->ns, e->irq, e->history, e->live,
			       e->detection, e->gpio_in, e->gpio_out,
			       e->status < 0 ? 0xffU : (unsigned int)(e->status & 0xff),
			       e->vbus < 0 ? 0xffU : (unsigned int)(e->vbus & 0xff));
	}
	mutex_unlock(&sgm->io_lock);
	return n;
}
static DEVICE_ATTR(p0_irqs, 0400, p0_irqs_show, NULL);

#ifdef CONFIG_JD_P10_PORT_OBSERVE
/* Passive fields only. Never call OEM is_hvdcp: it programs VINDPM. */
static int sgm_limit_sample(struct sgm4154x *sgm, u8 *data)
{
	static const u8 regs[] = { 8, 10, 0, 1, 2, 4, 6, 13, 15 };
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(regs); i++) {
		ret = sgm_read_locked(sgm, regs[i]);
		if (ret < 0)
			return ret;
		data[i] = ret;
	}
	for (i = ARRAY_SIZE(regs) - 1; i >= 0; i--) {
		ret = sgm_read_locked(sgm, regs[i]);
		if (ret < 0)
			return ret;
		if (ret != data[i])
			return -EAGAIN;
	}
	return 0;
}

static ssize_t p0_limits_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct sgm4154x *sgm = dev_get_drvdata(dev);
	u8 d[9];
	u64 start;
	int ret;

	mutex_lock(&sgm->io_lock);
	start = ktime_get_boottime_ns();
	ret = sgm_limit_sample(sgm, d);
	if (!ret)
		ret = scnprintf(buf, PAGE_SIZE,
				"%llu %llu irq=%u 08=%02x 0a=%02x 00=%02x 01=%02x "
				"02=%02x 04=%02x 06=%02x 0d=%02x 0f=%02x\n",
				start, ktime_get_boottime_ns(), sgm->irq_count,
				d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8]);
	mutex_unlock(&sgm->io_lock);
	return ret;
}
static DEVICE_ATTR(p0_limits, 0400, p0_limits_show, NULL);
#endif

static void sgm_remove_snapshot(void *dev)
{
	struct sgm4154x *sgm = dev_get_drvdata(dev);

	/* Devres actions run LIFO: this must run before sgm_unregister frees
	 * sgm->chg. Drop all sysfs users, then clear the stale pointer. */
#ifdef CONFIG_JD_P10_PORT_OBSERVE
	device_remove_file(dev, &dev_attr_p0_limits);
#endif
#ifdef CONFIG_JD_P10_CHG_DIAG
	device_remove_file(dev, &dev_attr_p0_ctrl);
	device_remove_file(dev, &dev_attr_p0_state);
#endif
	device_remove_file(dev, &dev_attr_p0_ibus);
	device_remove_file(dev, &dev_attr_p0_irqs);
	device_remove_file(dev, &dev_attr_p0_history);
	device_remove_file(dev, &dev_attr_p0_snapshot);
	if (sgm)
		sgm->chg = NULL;
}

static irqreturn_t sgm_irq(int irq, void *data)
{
	struct sgm4154x *sgm = data;

#ifdef CONFIG_JD_P10_IRQ_QUIET
	sgm->irq_count++;
	return IRQ_HANDLED;
#else
	if (sgm_capture(sgm, true))
		power_supply_changed(sgm->psy);
#ifdef CONFIG_JD_P10_CHG_ACTIVE
	if (queue_delayed_work(system_wq, &sgm->hvdcp_work,
			       msecs_to_jiffies(40000)))
		atomic_inc(&sgm->hvdcp_queue_ok);
	else
		atomic_inc(&sgm->hvdcp_queue_fail);
#endif
	return IRQ_HANDLED;
#endif
}

static void sgm_unregister(void *data)
{
	charger_device_unregister(data);
}

/* Compare DT offsets, not dynamically allocated Linux GPIO numbers. */
static int sgm_check_pins(struct device_node *node)
{
	struct of_phandle_args intr, enable;
	int ret;

	ret = of_parse_phandle_with_args(node, "sgm,irq-gpio", "#gpio-cells",
					 0, &intr);
	if (ret)
		return ret;
	ret = of_parse_phandle_with_args(node, "sgm,chg-en-gpio", "#gpio-cells",
					 0, &enable);
	if (!ret) {
		if (intr.np != enable.np || intr.args_count != 2 ||
		    enable.args_count != 2 || intr.args[0] != 20 ||
		    enable.args[0] != 166 || intr.args[1] || enable.args[1])
			ret = -EINVAL;
		of_node_put(enable.np);
	}
	of_node_put(intr.np);
	return ret;
}

static void sgm_unregister_otg_ws(void *ws)
{
	wakeup_source_unregister(ws);
}

static int sgm_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	struct device *dev = &client->dev;
	struct power_supply_config cfg = { .of_node = dev->of_node };
	struct sgm4154x *sgm;
	const char *name;
	int gpio, irq, part, ret;

	if (!of_device_is_compatible(dev->of_node, "sgm,sgm4154x") ||
	    client->addr != 0x1a ||
	    of_property_read_string(dev->of_node, "charger_name", &name) ||
	    strcmp(name, "primary_chg"))
		return -ENODEV;
	WRITE_ONCE(sgm_chip_enabled, false);
	if (!i2c_check_functionality(client->adapter,
#ifdef CONFIG_JD_P10_CHG_ACTIVE
				     I2C_FUNC_SMBUS_BYTE_DATA))
#else
				     I2C_FUNC_SMBUS_READ_BYTE_DATA))
#endif
		return -EOPNOTSUPP;

	sgm = devm_kzalloc(dev, sizeof(*sgm), GFP_KERNEL);
	if (!sgm)
		return -ENOMEM;
	sgm->client = client;
	mutex_init(&sgm->io_lock);
	mutex_init(&sgm->dpdm_lock);
	mutex_init(&sgm->otg_lock);
#ifdef CONFIG_JD_P10_CHG_ACTIVE
	INIT_DELAYED_WORK(&sgm->hvdcp_work, sgm_hvdcp_work);
#endif
	sgm->otg_ws = wakeup_source_register(NULL, "sgm415xx_otg_wakelock");
	if (!sgm->otg_ws)
		return -ENOMEM;
	ret = devm_add_action_or_reset(dev, sgm_unregister_otg_ws, sgm->otg_ws);
	if (ret)
		return ret;
	part = sgm_read(sgm, SGM_ID);
	if (part < 0)
		return part;
	if (!sgm_supported(part)) {
		dev_err(dev, "unexpected REG0B=%02x\n", part);
		return -ENODEV;
	}
	WRITE_ONCE(sgm_chip_enabled, true);
	ret = devm_add_action_or_reset(dev, sgm_clear_chip_enabled, NULL);
	if (ret)
		return ret;

	ret = sgm_check_pins(dev->of_node);
	if (ret) {
		dev_err(dev, "unexpected JD P10 GPIO description: %d\n", ret);
		return ret;
	}
	gpio = of_get_named_gpio(dev->of_node, "sgm,irq-gpio", 0);
	if (gpio < 0)
		return gpio;
	sgm->irq_gpio = gpio;
	ret = devm_gpio_request_one(dev, gpio, GPIOF_IN, "sgm4154x-int");
	if (ret)
		return ret;
	irq = gpio_to_irq(gpio);
	if (irq < 0)
		return irq;

	cfg.drv_data = sgm;
	sgm->psy = devm_power_supply_register(dev, &sgm_desc, &cfg);
	if (IS_ERR(sgm->psy))
		return PTR_ERR(sgm->psy);
#ifdef CONFIG_JD_P10_CHG_ACTIVE
	/* K332: register the work cancel action BEFORE request_irq. Devres
	 * actions run LIFO, so teardown frees the IRQ first and cancels the
	 * delayed work afterwards. The previous order cancelled the work
	 * while the IRQ was still live; a late IRQ could re-queue the work
	 * and run it after cancellation/teardown.
	 */
	ret = devm_add_action_or_reset(dev, sgm_cancel_hvdcp_work, sgm);
	if (ret)
		return ret;
#endif
	ret = devm_request_threaded_irq(dev, irq, NULL, sgm_irq,
					IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
					"sgm4154x", sgm);
	if (ret)
		return ret;

#ifdef CONFIG_JD_P10_CHG_ACTIVE
	ret = sgm_charge_init(sgm);
	if (ret)
		return ret;
	/* K222: leave ext_type UNKNOWN until a real Type-C attach invokes
	 * sgm_enable_chg_type_det(true). No probe-time DPDM before USB-ready and
	 * primary_chg registration (OEM twrp-dmesg has one detect at 6.98s,
	 * after set_usb_rdy at 6.895s).
	 */
#endif
	sgm_capture(sgm, false);
	i2c_set_clientdata(client, sgm);

	/* Publish the primary only after the IRQ and supply are ready. Register
	 * its devres unregister action before creating non-devm sysfs files so
	 * the LIFO teardown removes sysfs first and unregisters charger last. */
	sgm->chg = charger_device_register("primary_chg", dev, sgm, &sgm_ops,
					   &sgm_props);
	if (IS_ERR(sgm->chg))
		return PTR_ERR(sgm->chg);
	ret = devm_add_action_or_reset(dev, sgm_unregister, sgm->chg);
	if (ret)
		return ret;

	ret = device_create_file(dev, &dev_attr_p0_snapshot);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, sgm_remove_snapshot, dev);
	if (ret)
		return ret;

	ret = device_create_file(dev, &dev_attr_p0_ibus);
	if (ret)
		dev_warn(dev, "p0_ibus unavailable: %d\n", ret);

	ret = device_create_file(dev, &dev_attr_p0_history);
	if (ret)
		dev_warn(dev, "p0_history unavailable: %d\n", ret);

	ret = device_create_file(dev, &dev_attr_p0_irqs);
	if (ret)
		dev_warn(dev, "p0_irqs unavailable: %d\n", ret);

#ifdef CONFIG_JD_P10_PORT_OBSERVE
	ret = device_create_file(dev, &dev_attr_p0_limits);
	if (ret)
		dev_warn(dev, "p0_limits unavailable: %d\n", ret);
#endif

#ifdef CONFIG_JD_P10_CHG_DIAG
	ret = device_create_file(dev, &dev_attr_p0_ctrl);
	if (ret)
		dev_warn(dev, "p0_ctrl unavailable: %d\n", ret);
	ret = device_create_file(dev, &dev_attr_p0_state);
	if (ret)
		dev_warn(dev, "p0_state unavailable: %d\n", ret);
#endif

#ifdef CONFIG_JD_P10_CHG_ACTIVE
	/* K222: cached ext_type; probe log never sleeps or consumes a gate. */
	dev_info(dev, "P0 active REG0B=%02x primary_chg [%s] irq=%d type=%d K194 chg_diag=%d\n",
		 part, sgm_props.alias_name, irq, READ_ONCE(sgm->ext_type),
		 IS_ENABLED(CONFIG_JD_P10_CHG_DIAG));
#else
	dev_info(dev, "P0 read-only REG0B=%02x primary_chg [%s] irq=%d type=%d\n",
		 part, sgm_props.alias_name, irq, READ_ONCE(sgm->ext_type));
#endif
	power_supply_changed(sgm->psy);
	return 0;
}

static const struct of_device_id sgm_of_match[] = {
	{ .compatible = "sgm,sgm4154x" },
	{ }
};
MODULE_DEVICE_TABLE(of, sgm_of_match);

static struct i2c_driver sgm_driver = {
	.driver = {
		.name = "sgm4154x",
		.of_match_table = sgm_of_match,
		.suppress_bind_attrs = true,
	},
	.probe = sgm_probe,
};
builtin_i2c_driver(sgm_driver);

MODULE_DESCRIPTION("JD P10 SGM4154x read-only primary charger diagnostics");
MODULE_LICENSE("GPL");
