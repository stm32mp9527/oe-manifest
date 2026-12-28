// SPDX-License-Identifier: GPL-2.0
/*
 * mp135_adc_stream.c - STM32MP135 ADC high-rate streaming device.
 *
 * Why this driver exists
 * ----------------------
 * The in-tree stm32-adc driver is an IIO driver: it moves one scan per DMA
 * request into a PAGE_SIZE bounce buffer and calls iio_push_to_buffers() per
 * scan.  At 5 MS/s that is 5e6 pushes/second on a single Cortex-A7, and an
 * overrun stops the converter until user space toggles the buffer again.
 *
 * This driver keeps the analogue setup rules of the in-tree driver (power-up,
 * calibration, SMP encoding, sequence registers) but replaces the delivery
 * path: one large coherent ring, one DMA period per block, mmap + poll +
 * ioctl, and overruns are counted instead of aborting the stream.
 *
 * It binds to its own compatible and expects the SoC's st,stm32mp13-adc-core
 * node to be disabled, so the two drivers never touch the same registers.
 *
 * Register level facts (DS13483 / RM0475, mirrored in stm32-adc-core.h):
 *   - ADC instance registers start at the node's reg base; the ADC1/ADC2
 *     common block sits at +0x300 (CCR at +0x308).
 *   - CFGR: DMAEN bit0, DMACFG bit1, RES[4:3], EXTEN[11:10], OVRMOD bit12,
 *     CONT bit13.
 *   - ISR: ADRDY bit0, EOC bit2, EOS bit3, OVR bit4.
 *   - CR : ADEN bit0, ADDIS bit1, ADSTART bit2, ADSTP bit3, ADVREGEN bit28,
 *     DEEPPWD bit29, ADCAL bit31.
 *   - SMPR1/2: three bits per channel, channels 0..9 then 10..18.
 *   - SQR1..4: L in SQR1[3:0], SQ1..SQ4 in SQR1, SQ5..SQ8 in SQR2, ...
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/dmaengine.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/regulator/consumer.h>
#include <linux/reset.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#include "mp135_adc_math.h"
#include "mp135_adc_stream_uapi.h"

/* ---- ADC instance registers -------------------------------------------- */
#define ADC_ISR			0x00
#define ADC_IER			0x04
#define ADC_CR			0x08
#define ADC_CFGR		0x0c
#define ADC_CFGR2		0x10
#define ADC_SMPR1		0x14
#define ADC_SMPR2		0x18
#define ADC_SQR1		0x30
#define ADC_SQR2		0x34
#define ADC_SQR3		0x38
#define ADC_SQR4		0x3c
#define ADC_DR			0x40
#define ADC_DIFSEL		0xb0
#define ADC_CALFACT		0xb4

/* ISR / IER bits */
#define ISR_ADRDY		BIT(0)
#define ISR_EOC			BIT(2)
#define ISR_EOS			BIT(3)
#define ISR_OVR			BIT(4)
#define IER_OVRIE		BIT(4)

/* CR bits */
#define CR_ADEN			BIT(0)
#define CR_ADDIS		BIT(1)
#define CR_ADSTART		BIT(2)
#define CR_ADSTP		BIT(3)
#define CR_ADVREGEN		BIT(28)
#define CR_DEEPPWD		BIT(29)
#define CR_ADCALDIF		BIT(30)
#define CR_ADCAL		BIT(31)

/* CFGR bits */
#define CFGR_DMAEN		BIT(0)
#define CFGR_DMACFG		BIT(1)
#define CFGR_RES_SHIFT		3
#define CFGR_RES_MASK		GENMASK(4, 3)
#define CFGR_OVRMOD		BIT(12)
#define CFGR_CONT		BIT(13)

#define ADC_TIMEOUT_US		100000
#define MP135_MAX_SLOTS		MP135_ADC_MAX_CH

struct mp135_adc {
	struct device		*dev;
	void __iomem		*base;
	phys_addr_t		base_phys;
	struct clk		*clk_bus;
	struct clk		*clk_adc;
	struct reset_control	*rst;
	struct regulator	*vref;
	u32			vref_mv;

	struct dma_chan		*dma;
	void			*buf;		/* control page + ring, coherent */
	dma_addr_t		buf_dma;
	u32			ring_alloc;	/* allocated ring capacity */
	u32			ring_bytes;	/* active DMA window, <= ring_alloc */
	u32			block_bytes;

	/* immutable after SET_CONFIG */
	u32			n_slots;
	u32			slot[MP135_MAX_SLOTS];
	u32			smp[MP135_MAX_SLOTS];
	u32			res_bits;
	u32			diff_mask;	/* DIFSEL bits from DT */
	u64			adc_hz;
	u64			rate_hz;
	u32			n_blocks;

	/* stream state, protected by lock (producer) + mtx (control plane) */
	spinlock_t		lock;
	struct mutex		mtx;
	bool			running;
	bool			open;
	u64			seq;
	u64			head;
	u64			lost;
	u64			t0_ns;
	ktime_t			last_cb;
	u32			last_ovr;
	u32			max_isr_gap_us;

	atomic64_t		ovr;
	atomic64_t		gaps;
	atomic64_t		published;
	atomic64_t		discarded;
	atomic64_t		start_ns;

	wait_queue_head_t	wq;
	struct miscdevice	misc;
	char			name[16];

	struct mp135_adc_control *ctrl;	/* first page of buf */
	u8			*ring;		/* buf + PAGE_SIZE */
};

static inline u32 adc_rd(struct mp135_adc *adc, u32 off)
{
	return readl(adc->base + off);
}

static inline void adc_wr(struct mp135_adc *adc, u32 off, u32 val)
{
	writel(val, adc->base + off);
}

static inline void adc_set(struct mp135_adc *adc, u32 off, u32 bits)
{
	adc_wr(adc, off, adc_rd(adc, off) | bits);
}

static inline void adc_clr(struct mp135_adc *adc, u32 off, u32 bits)
{
	adc_wr(adc, off, adc_rd(adc, off) & ~bits);
}

/* ---- ADC power / calibration ------------------------------------------- */

static void mp135_adc_power_down(struct mp135_adc *adc)
{
	adc_clr(adc, ADC_CR, CR_ADVREGEN);
	adc_set(adc, ADC_CR, CR_DEEPPWD);
}

static int mp135_adc_power_up(struct mp135_adc *adc)
{
	u32 val;
	int ret;

	adc_clr(adc, ADC_CR, CR_DEEPPWD);
	adc_set(adc, ADC_CR, CR_ADVREGEN);

	/*
	 * MP13 has no VREGREADY in ISR (stm32mp13_adc_cfg.has_vregready is
	 * false), so the regulator start-up time is a fixed 10 us delay, same
	 * as the in-tree driver does for this SoC.
	 */
	usleep_range(10, 20);

	/* Offset calibration: ADEN must be 0, ADCAL self-clears when done. */
	if (adc_rd(adc, ADC_CR) & CR_ADEN) {
		adc_set(adc, ADC_CR, CR_ADDIS);
		ret = readl_poll_timeout(adc->base + ADC_CR, val,
					 !(val & CR_ADEN), 10, ADC_TIMEOUT_US);
		if (ret) {
			dev_err(adc->dev, "ADDIS timeout\n");
			goto pwr_dwn;
		}
	}

	/* DIFSEL must be written while the ADC is disabled (RM0475 26.4.7). */
	adc_wr(adc, ADC_DIFSEL, adc->diff_mask);

	adc_clr(adc, ADC_CR, CR_ADCALDIF);
	adc_set(adc, ADC_CR, CR_ADCAL);
	ret = readl_poll_timeout(adc->base + ADC_CR, val, !(val & CR_ADCAL),
				 10, ADC_TIMEOUT_US);
	if (ret) {
		dev_err(adc->dev, "calibration (single-ended) timeout\n");
		goto pwr_dwn;
	}
	if (adc->diff_mask) {
		adc_set(adc, ADC_CR, CR_ADCALDIF);
		adc_set(adc, ADC_CR, CR_ADCAL);
		ret = readl_poll_timeout(adc->base + ADC_CR, val,
					 !(val & CR_ADCAL), 10, ADC_TIMEOUT_US);
		adc_clr(adc, ADC_CR, CR_ADCALDIF);
		if (ret) {
			dev_err(adc->dev, "calibration (differential) timeout\n");
			goto pwr_dwn;
		}
	}

	adc_set(adc, ADC_CR, CR_ADEN);
	ret = readl_poll_timeout(adc->base + ADC_ISR, val, val & ISR_ADRDY,
				 10, ADC_TIMEOUT_US);
	if (ret) {
		dev_err(adc->dev, "ADRDY timeout\n");
		goto pwr_dwn;
	}

	return 0;

pwr_dwn:
	mp135_adc_power_down(adc);
	return ret;
}

static void mp135_adc_disable(struct mp135_adc *adc)
{
	u32 val;

	if (adc_rd(adc, ADC_CR) & CR_ADEN) {
		adc_set(adc, ADC_CR, CR_ADDIS);
		if (readl_poll_timeout(adc->base + ADC_CR, val,
				       !(val & CR_ADEN), 10, ADC_TIMEOUT_US))
			dev_warn(adc->dev, "disable timeout\n");
	}
	mp135_adc_power_down(adc);
}

/* ---- sequence / sampling time ------------------------------------------ */

static void mp135_adc_smpr_write(struct mp135_adc *adc, u32 ch, u32 smp_idx)
{
	u32 reg = ch < 10 ? ADC_SMPR1 : ADC_SMPR2;
	u32 shift = (ch % 10) * 3;
	u32 val = adc_rd(adc, reg);

	val &= ~GENMASK(shift + 2, shift);
	val |= smp_idx << shift;
	adc_wr(adc, reg, val);
}

static void mp135_adc_sequence_write(struct mp135_adc *adc)
{
	static const u32 sq_reg[16] = {
		ADC_SQR1, ADC_SQR1, ADC_SQR1, ADC_SQR1,
		ADC_SQR2, ADC_SQR2, ADC_SQR2, ADC_SQR2,
		ADC_SQR3, ADC_SQR3, ADC_SQR3, ADC_SQR3,
		ADC_SQR4, ADC_SQR4, ADC_SQR4, ADC_SQR4,
	};
	u32 i, val;

	val = adc_rd(adc, ADC_SQR1) & ~GENMASK(3, 0);
	val |= (adc->n_slots - 1) & 0xf;
	adc_wr(adc, ADC_SQR1, val);

	for (i = 0; i < adc->n_slots; i++) {
		/* SQ1 sits at bit 6, SQ2 at 12, SQ3 at 18, SQ4 at 24 */
		u32 shift = ((i % 4) + 1) * 6;
		val = adc_rd(adc, sq_reg[i]) & ~GENMASK(shift + 4, shift);
		val |= (adc->slot[i] & 0x1f) << shift;
		adc_wr(adc, sq_reg[i], val);

		mp135_adc_smpr_write(adc, adc->slot[i], adc->smp[i]);
	}
}

/* ---- configuration solving --------------------------------------------- */

static int mp135_adc_apply_config(struct mp135_adc *adc, u32 n_ch,
				  const u32 *ch, u32 rate_hz, u32 block,
				  u32 ring)
{
	u32 smp[MP135_MAX_SLOTS];
	u32 slot[MP135_MAX_SLOTS];
	u64 adc_hz, new_rate;
	int ret;
	u32 i;

	if (!n_ch || n_ch > MP135_MAX_SLOTS || !block || !ring)
		return -EINVAL;

	adc_hz = clk_get_rate(adc->clk_adc);
	if (!adc_hz)
		return -EIO;

	/* Validate and compute everything before touching adc-> state, so a
	 * rejected SET_CONFIG leaves the previous configuration intact. */
	for (i = 0; i < n_ch; i++) {
		if (ch[i] > 18)
			return -EINVAL;
		slot[i] = ch[i];
		smp[i] = 0;	/* fastest: tS = 2.5 ADC clocks */
	}

	new_rate = mp135_rate_max_hz(adc_hz, n_ch, 12);
	if (rate_hz && rate_hz < new_rate) {
		ret = mp135_pick_smp(adc_hz, n_ch, 12, rate_hz, smp);
		if (ret < 0)
			return -EINVAL;
		new_rate = mp135_rate_hz(adc_hz, smp, n_ch, 12);
	}

	ret = mp135_check_geometry(block, ring, n_ch, MP135_ADC_MAX_META);
	if (ret)
		return ret;

	adc->adc_hz = adc_hz;
	adc->rate_hz = new_rate;
	adc->n_slots = n_ch;
	adc->res_bits = 12;
	for (i = 0; i < n_ch; i++) {
		adc->slot[i] = slot[i];
		adc->smp[i] = smp[i];
	}
	adc->block_bytes = block;
	adc->ring_bytes = ring;
	adc->n_blocks = ring / block;

	return 0;
}

/* ---- DMA --------------------------------------------------------------- */

static void mp135_adc_publish(struct mp135_adc *adc, bool discont, bool err)
{
	u32 block = adc->block_bytes;
	u64 head, tail, lost = 0;
	unsigned long flags;
	struct mp135_adc_block_meta *m;
	u64 seq;
	u32 ovr_now, ovr_delta;

	spin_lock_irqsave(&adc->lock, flags);

	seq = adc->seq;
	head = adc->head + block;

	tail = READ_ONCE(adc->ctrl->read_offset);
	if (head - tail > adc->ring_bytes) {
		lost = head - adc->ring_bytes - tail;
		adc->lost += lost;
		/* lost is in bytes; the counter reports whole blocks. */
		atomic64_add(div64_u64(lost, block), &adc->discarded);
	}

	m = &adc->ctrl->meta[seq % MP135_ADC_MAX_META];
	ovr_now = (u32)atomic64_read(&adc->ovr);
	ovr_delta = ovr_now - adc->last_ovr;
	adc->last_ovr = ovr_now;

	m->seq = seq;
	m->t_first_ns = adc->ctrl->t0_mono_ns + mp135_block_t_ns(block, adc->rate_hz, seq);
	m->t_done_ns = ktime_get_mono_fast_ns();
	m->samples = mp135_block_samples(block);
	m->ovr_delta = ovr_delta > 0xffff ? 0xffff : ovr_delta;
	m->flags = (discont ? MP135_ADC_BF_DISCONT : 0) |
		   (err ? MP135_ADC_BF_DMA_ERR : 0) |
		   (seq == 0 ? MP135_ADC_BF_FIRST : 0);

	adc->seq = seq + 1;
	adc->head = head;
	adc->last_cb = ktime_get();

	WRITE_ONCE(adc->ctrl->write_offset, head);
	WRITE_ONCE(adc->ctrl->lost_bytes, adc->lost);
	WRITE_ONCE(adc->ctrl->blocks_published, seq + 1);
	WRITE_ONCE(adc->ctrl->flags, adc->ctrl->flags & ~MP135_ADC_F_FIRST_BLOCK);

	spin_unlock_irqrestore(&adc->lock, flags);

	atomic64_inc(&adc->published);
	wake_up_interruptible(&adc->wq);
}

static void mp135_adc_dma_cb(void *data)
{
	struct mp135_adc *adc = data;
	u32 isr, ovr;
	bool discont = false;

	isr = adc_rd(adc, ADC_ISR);
	if (isr & ISR_OVR) {
		adc_wr(adc, ADC_ISR, ISR_OVR);
		ovr = (u32)atomic64_inc_return(&adc->ovr);
		atomic64_inc(&adc->gaps);
		WRITE_ONCE(adc->ctrl->gap_events, (u64)atomic64_read(&adc->gaps));
		WRITE_ONCE(adc->ctrl->overruns, (u64)ovr);
		discont = true;
	}

	if (adc->last_cb) {
		s64 gap = ktime_us_delta(ktime_get(), adc->last_cb);
		if (gap > 0 && gap > (s64)adc->max_isr_gap_us)
			adc->max_isr_gap_us = (u32)gap;
	}

	mp135_adc_publish(adc, discont, false);
}

static int mp135_adc_dma_start(struct mp135_adc *adc)
{
	struct dma_slave_config cfg = { };
	struct dma_async_tx_descriptor *desc;
	dma_cookie_t cookie;
	int ret;

	cfg.direction = DMA_DEV_TO_MEM;
	cfg.src_addr = adc->base_phys + ADC_DR;
	cfg.src_addr_width = DMA_SLAVE_BUSWIDTH_2_BYTES;

	ret = dmaengine_slave_config(adc->dma, &cfg);
	if (ret)
		return ret;

	desc = dmaengine_prep_dma_cyclic(adc->dma, adc->buf_dma + PAGE_SIZE,
					 adc->ring_bytes, adc->block_bytes,
					 DMA_DEV_TO_MEM, DMA_PREP_INTERRUPT);
	if (!desc)
		return -EBUSY;

	desc->callback = mp135_adc_dma_cb;
	desc->callback_param = adc;

	cookie = dmaengine_submit(desc);
	ret = dma_submit_error(cookie);
	if (ret) {
		dmaengine_terminate_sync(adc->dma);
		return ret;
	}

	dma_async_issue_pending(adc->dma);
	return 0;
}

/* ---- start / stop ------------------------------------------------------ */


/*
 * Fill the control page with the static geometry.  Called once at probe so
 * that user space can mmap the ring before START (the documented UAPI order),
 * and again on every START to reset the per-run counters.
 */
static void mp135_adc_ctrl_init(struct mp135_adc *adc)
{
	u32 i;

	memset(adc->ctrl, 0, sizeof(*adc->ctrl));
	adc->ctrl->api_version = MP135_ADC_API_VERSION;
	adc->ctrl->sample_size = 2;
	adc->ctrl->resolution_bits = adc->res_bits;
	adc->ctrl->sample_rate_hz = (u32)adc->rate_hz;
	adc->ctrl->ring_size = adc->ring_bytes;
	adc->ctrl->block_bytes = adc->block_bytes;
	adc->ctrl->n_channels = adc->n_slots;
	for (i = 0; i < adc->n_slots; i++) {
		adc->ctrl->channel[i] = adc->slot[i];
		adc->ctrl->smp_cycles[i] = adc->smp[i];
	}
	adc->ctrl->sample_clock_hz = (u32)adc->adc_hz;
	adc->ctrl->state = MP135_ADC_STATE_STOPPED;
	adc->ctrl->flags = MP135_ADC_F_FIRST_BLOCK;
}

static int mp135_adc_start_locked(struct mp135_adc *adc)
{
	u32 val;
	int ret;

	ret = clk_prepare_enable(adc->clk_bus);
	if (ret)
		return ret;
	ret = clk_prepare_enable(adc->clk_adc);
	if (ret)
		goto err_bus;

	/*
	 * Common block: select adc_ker_ck directly (CKMODE=0) and bypass the
	 * prescaler (PRESC=0).  The in-tree core driver may have left PRESC=1
	 * from an earlier user; the rate arithmetic in mp135_adc_math.h assumes
	 * the full adc_ker_ck rate.
	 */
	/* PRESC is ignored while ADEN=1; make sure the ADC is off first. */
	mp135_adc_disable(adc);

	val = readl(adc->base + 0x308);
	/* VREFINT (ADC1 channel 18) needs CCR.VREFEN. */
	val &= ~BIT(22);
	for (u32 i = 0; i < adc->n_slots; i++)
		if (adc->slot[i] == 18)
			val |= BIT(22);
	val &= ~(GENMASK(21, 18) | GENMASK(17, 16));
	writel(val, adc->base + 0x308);
	ret = mp135_adc_power_up(adc);
	if (ret)
		goto err_clk;

	/* No oversampling: one conversion per ADC clock group. */
	adc_wr(adc, ADC_CFGR2, 0);

	/* CFGR: no trigger, DMA bits off until the ring is armed. */
	val = adc_rd(adc, ADC_CFGR);
	val &= ~(CFGR_RES_MASK | GENMASK(11, 10) | CFGR_DMAEN | CFGR_DMACFG);
	val |= (0u << CFGR_RES_SHIFT);	/* 0 == 12-bit on MP13 */
	val |= CFGR_CONT | CFGR_OVRMOD;	/* free running; overwrite on overrun */
	adc_wr(adc, ADC_CFGR, val);

	/*
	 * CONT is the one bit this driver cannot live without, and its position
	 * differs between ADC generations.  Verify the write instead of
	 * producing a silently single-shot stream.
	 */
	if (!(adc_rd(adc, ADC_CFGR) & CFGR_CONT)) {
		dev_err(adc->dev, "CFGR.CONT is not writable, aborting\n");
		ret = -EINVAL;
		goto err_adc;
	}

	mp135_adc_sequence_write(adc);

	adc->seq = 0;
	adc->head = 0;
	adc->lost = 0;
	adc->last_ovr = 0;
	adc->max_isr_gap_us = 0;
	adc->last_cb = 0;
	mp135_adc_ctrl_init(adc);
	adc->t0_ns = ktime_get_mono_fast_ns();
	adc->ctrl->t0_mono_ns = adc->t0_ns;

	ret = mp135_adc_dma_start(adc);
	if (ret) {
		dev_err(adc->dev, "DMA start failed: %d\n", ret);
		goto err_adc;
	}

	/* Arm the ADC's DMA request only now: the ring is already listening. */
	adc_set(adc, ADC_CFGR, CFGR_DMAEN | CFGR_DMACFG);

	/*
	 * No ADC interrupt is requested: OVR is sticky and is polled from the
	 * DMA callback, which runs once per block (6.5 ms at 5 MS/s).  That
	 * bounds detection latency to one block and avoids depending on the
	 * stm32-adc-core interrupt domain, which is gone once that node is
	 * disabled.
	 */
	adc_wr(adc, ADC_ISR, ISR_OVR);
	adc_set(adc, ADC_CR, CR_ADSTART);

	adc->running = true;
	adc->ctrl->state = MP135_ADC_STATE_RUNNING;

	return 0;

err_adc:
	mp135_adc_disable(adc);
err_clk:
	clk_disable_unprepare(adc->clk_adc);
err_bus:
	clk_disable_unprepare(adc->clk_bus);
	return ret;
}

static void mp135_adc_stop_locked(struct mp135_adc *adc)
{
	if (!adc->running)
		return;

	/*
	 * A pending OVR can wedge the conversion state machine: ADSTP/ADDIS
	 * then leave ADSTART set and the next START never converts.  Clear it
	 * before stopping the DMA and disabling the ADC.
	 */
	adc_wr(adc, ADC_ISR, ISR_OVR);

	/*
	 * Stop the DMA request path first, then disable the ADC.  In free-
	 * running (CONT=1) + cyclic DMA mode ADSTP does not clear ADSTART on
	 * this part, so the next START would see a stuck ADSTART and never
	 * convert.  ADDIS stops the ongoing conversion and disables the ADC.
	 */
	adc_clr(adc, ADC_CFGR, CFGR_DMAEN | CFGR_DMACFG);
	dmaengine_terminate_sync(adc->dma);

	/*
	 * ADSTART is sticky once the free-running state machine has wedged.
	 * A peripheral reset is the only reliable way to clear it, and it also
	 * clears a pending OVR.  reset-names = "adc" points at RCC ADC1_R.
	 */
	if (adc->rst) {
		reset_control_assert(adc->rst);
		udelay(10);
		reset_control_deassert(adc->rst);
	}
	mp135_adc_disable(adc);

	adc->running = false;
	adc->ctrl->state = MP135_ADC_STATE_STOPPED;
	clk_disable_unprepare(adc->clk_adc);
	clk_disable_unprepare(adc->clk_bus);

	wake_up_interruptible_all(&adc->wq);
}

/* ---- file operations --------------------------------------------------- */

static int mp135_adc_open(struct inode *inode, struct file *file)
{
	struct mp135_adc *adc = container_of(file->private_data,
					     struct mp135_adc, misc);

	mutex_lock(&adc->mtx);
	if (adc->open) {
		mutex_unlock(&adc->mtx);
		return -EBUSY;
	}
	adc->open = true;
	mutex_unlock(&adc->mtx);

	file->private_data = adc;
	return 0;
}

static int mp135_adc_release(struct inode *inode, struct file *file)
{
	struct mp135_adc *adc = file->private_data;

	mutex_lock(&adc->mtx);
	mp135_adc_stop_locked(adc);
	adc->open = false;
	mutex_unlock(&adc->mtx);

	return 0;
}

static ssize_t mp135_adc_read(struct file *file, char __user *to,
			      size_t count, loff_t *ppos)
{
	struct mp135_adc *adc = file->private_data;
	u64 head, tail;
	size_t avail, n;
	u32 ring_off;
	u64 rem64;
	int ret;

	if (count < 2)
		return -EINVAL;

	for (;;) {
		head = READ_ONCE(adc->ctrl->write_offset);
		tail = READ_ONCE(adc->ctrl->read_offset);
		avail = (size_t)(head - tail);
		if (avail)
			break;
		if (!adc->running)
			return 0;
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;

		ret = wait_event_interruptible(adc->wq,
					       READ_ONCE(adc->ctrl->write_offset) !=
					       READ_ONCE(adc->ctrl->read_offset) ||
					       !adc->running);
		if (ret)
			return ret;
		if (!adc->running &&
		    READ_ONCE(adc->ctrl->write_offset) ==
		    READ_ONCE(adc->ctrl->read_offset))
			return 0;
	}

	/*
	 * If the producer lapped the reader, the oldest bytes are gone.  Resync
	 * instead of returning data that the DMA may be overwriting right now.
	 */
	if (avail > adc->ring_bytes) {
		tail = head - adc->ring_bytes;
		WRITE_ONCE(adc->ctrl->read_offset, tail);
		avail = adc->ring_bytes;
	}

	/*
	 * Never cross the ring wrap in one call: keeps the copy trivially correct.
	 * tail is a monotonic 64-bit byte counter (it wraps 4 GiB every ~430 s
	 * at 5 MS/s), so the modulo must use the kernel helper instead of
	 * emitting a libgcc __aeabi_uldivmod call, which modules cannot link.
	 */
	div64_u64_rem(tail, adc->ring_bytes, &rem64);
	ring_off = (u32)rem64;
	n = min_t(size_t, count, avail);
	n = min_t(size_t, n, adc->ring_bytes - ring_off);
	n &= ~(size_t)1;	/* whole samples only */
	if (!n)
		return -EIO;

	if (copy_to_user(to, adc->ring + ring_off, n))
		return -EFAULT;

	WRITE_ONCE(adc->ctrl->read_offset, tail + n);
	return n;
}

static __poll_t mp135_adc_poll(struct file *file, poll_table *wait)
{
	struct mp135_adc *adc = file->private_data;
	__poll_t mask = 0;

	poll_wait(file, &adc->wq, wait);

	if (READ_ONCE(adc->ctrl->write_offset) != READ_ONCE(adc->ctrl->read_offset))
		mask |= EPOLLIN | EPOLLRDNORM;
	if (atomic64_read(&adc->gaps) || !adc->running)
		mask |= EPOLLERR;
	if (!adc->running && !(mask & EPOLLIN))
		mask |= EPOLLHUP;

	return mask;
}

static int mp135_adc_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct mp135_adc *adc = file->private_data;
	unsigned long size = vma->vm_end - vma->vm_start;
	unsigned long off = vma->vm_pgoff << PAGE_SHIFT;
	phys_addr_t pfn;

	if (off == MP135_ADC_CTRL_OFF) {
		if (size > MP135_ADC_CTRL_BYTES)
			return -EINVAL;
		pfn = adc->buf_dma;
	} else if (off >= MP135_ADC_DATA_OFF) {
		off -= MP135_ADC_DATA_OFF;
		if (off >= adc->ring_bytes || size > adc->ring_bytes - off)
			return -EINVAL;
		pfn = adc->buf_dma + MP135_ADC_DATA_OFF + off;
	} else {
		return -EINVAL;
	}

	/*
	 * Map by the DMA handle, not virt_to_page(cpu): dma_alloc_coherent()
	 * may hand back a remapped/vmap address, for which virt_to_page() is
	 * not valid.  buf_dma is the physically contiguous base of both the
	 * control page and the ring.
	 */
	/*
	 * The buffer is normal DDR, not a device register.  Mapping normal
	 * memory as Device (pgprot_noncached) makes ARMv7 raise an external
	 * abort on some accesses; write-combine is the correct DMA attribute.
	 */
	return remap_pfn_range(vma, vma->vm_start, pfn >> PAGE_SHIFT,
			       size, pgprot_writecombine(vma->vm_page_prot));
}

static int mp135_adc_get_caps(struct mp135_adc *adc, void __user *arg)
{
	struct mp135_adc_caps caps = { };
	u64 adc_hz = clk_get_rate(adc->clk_adc);

	caps.api_version = MP135_ADC_API_VERSION;
	caps.sample_size = 2;
	caps.max_channels = MP135_MAX_SLOTS;
	caps.resolution_bits = 12;
	caps.fast_mask = 0x3f;		/* VIN[0:5] are the 5 MS/s class pins */
	caps.sample_clock_hz = (u32)adc_hz;
	caps.max_rate_hz = (u32)mp135_rate_max_hz(adc_hz, 1, 12);
	caps.min_block_bytes = 1024;
	caps.max_block_bytes = adc->ring_alloc / 2;
	caps.max_ring_bytes = adc->ring_bytes;
	caps.max_meta = MP135_ADC_MAX_META;

	return copy_to_user(arg, &caps, sizeof(caps)) ? -EFAULT : 0;
}

static void mp135_adc_fill_config(struct mp135_adc *adc,
				  struct mp135_adc_config *cfg)
{
	u32 i;

	memset(cfg, 0, sizeof(*cfg));
	cfg->n_channels = adc->n_slots;
	for (i = 0; i < adc->n_slots; i++) {
		cfg->channel[i] = adc->slot[i];
		cfg->smp_cycles[i] = adc->smp[i];
	}
	cfg->resolution_bits = adc->res_bits;
	cfg->block_bytes = adc->block_bytes;
	cfg->n_blocks = adc->n_blocks;
	cfg->rate_hz = (u32)adc->rate_hz;
}

static int mp135_adc_set_config(struct mp135_adc *adc, void __user *arg)
{
	struct mp135_adc_config cfg;
	u32 block, ring;
	int ret;

	if (copy_from_user(&cfg, arg, sizeof(cfg)))
		return -EFAULT;

	mutex_lock(&adc->mtx);
	if (adc->running) {
		mutex_unlock(&adc->mtx);
		return -EBUSY;
	}

	if (cfg.resolution_bits && cfg.resolution_bits != 12) {
		mutex_unlock(&adc->mtx);
		return -EINVAL;
	}

	block = cfg.block_bytes ?: adc->block_bytes;
	ring = cfg.n_blocks ? cfg.n_blocks * block : adc->ring_bytes;

	/* Never let a configuration point the DMA past the allocation. */
	if (!block || !ring || ring > adc->ring_alloc) {
		mutex_unlock(&adc->mtx);
		return -EINVAL;
	}

	if (cfg.n_channels)
		ret = mp135_adc_apply_config(adc, cfg.n_channels, cfg.channel,
					     cfg.rate_hz, block, ring);
	else
		ret = mp135_adc_apply_config(adc, adc->n_slots, adc->slot,
					     cfg.rate_hz, block, ring);
	if (ret) {
		mutex_unlock(&adc->mtx);
		return ret;
	}

	mp135_adc_fill_config(adc, &cfg);
	mutex_unlock(&adc->mtx);

	return copy_to_user(arg, &cfg, sizeof(cfg)) ? -EFAULT : 0;
}

static long mp135_adc_ioctl(struct file *file, unsigned int cmd,
			    unsigned long arg)
{
	struct mp135_adc *adc = file->private_data;
	void __user *uarg = (void __user *)arg;
	struct mp135_adc_stats st;
	struct mp135_adc_position pos;
	struct mp135_adc_config cfg;
	u32 rate;
	int ret = 0;

	switch (cmd) {
	case MP135_ADC_IOC_GET_CAPS:
		return mp135_adc_get_caps(adc, uarg);

	case MP135_ADC_IOC_GET_CONFIG:
		mutex_lock(&adc->mtx);
		mp135_adc_fill_config(adc, &cfg);
		mutex_unlock(&adc->mtx);
		return copy_to_user(uarg, &cfg, sizeof(cfg)) ? -EFAULT : 0;

	case MP135_ADC_IOC_SET_CONFIG:
		return mp135_adc_set_config(adc, uarg);

	case MP135_ADC_IOC_SET_RATE:
		if (copy_from_user(&rate, uarg, sizeof(rate)))
			return -EFAULT;
		mutex_lock(&adc->mtx);
		if (adc->running)
			ret = -EBUSY;
		else
			ret = mp135_adc_apply_config(adc, adc->n_slots,
						     adc->slot, rate,
						     adc->block_bytes,
						     adc->ring_bytes);
		mutex_unlock(&adc->mtx);
		if (ret)
			return ret;
		rate = (u32)adc->rate_hz;
		return copy_to_user(uarg, &rate, sizeof(rate)) ? -EFAULT : 0;

	case MP135_ADC_IOC_START:
		mutex_lock(&adc->mtx);
		if (adc->running)
			ret = -EBUSY;
		else
			ret = mp135_adc_start_locked(adc);
		mutex_unlock(&adc->mtx);
		return ret;

	case MP135_ADC_IOC_STOP:
		mutex_lock(&adc->mtx);
		mp135_adc_stop_locked(adc);
		mutex_unlock(&adc->mtx);
		return 0;

	case MP135_ADC_IOC_FLUSH:
		WRITE_ONCE(adc->ctrl->read_offset,
			   READ_ONCE(adc->ctrl->write_offset));
		return 0;

	case MP135_ADC_IOC_GET_POSITION:
		pos.write_offset = READ_ONCE(adc->ctrl->write_offset);
		pos.read_offset = READ_ONCE(adc->ctrl->read_offset);
		pos.block_seq = adc->seq;
		pos.lost_bytes = READ_ONCE(adc->ctrl->lost_bytes);
		pos.gap_events = atomic64_read(&adc->gaps);
		pos.state = adc->ctrl->state;
		pos.flags = adc->ctrl->flags;
		return copy_to_user(uarg, &pos, sizeof(pos)) ? -EFAULT : 0;

	case MP135_ADC_IOC_STATS: {
		unsigned long flags;
		u64 head, lost;

		spin_lock_irqsave(&adc->lock, flags);
		head = adc->head;
		lost = adc->lost;
		spin_unlock_irqrestore(&adc->lock, flags);

		memset(&st, 0, sizeof(st));
		st.samples_total = head / 2;
		st.samples_lost = lost / 2;
		st.overruns = (u32)atomic64_read(&adc->ovr);
		st.sample_rate_hz = (u32)adc->rate_hz;
		st.resolution_bits = adc->res_bits;
		st.state = adc->ctrl->state;
		st.blocks_published = atomic64_read(&adc->published);
		st.blocks_discarded = atomic64_read(&adc->discarded);
		st.gap_events = atomic64_read(&adc->gaps);
		st.max_isr_gap_us = adc->max_isr_gap_us;
		st.sample_clock_hz = (u32)adc->adc_hz;
		return copy_to_user(uarg, &st, sizeof(st)) ? -EFAULT : 0;
	}

	case MP135_ADC_IOC_RESET_STATS:
		atomic64_set(&adc->ovr, 0);
		atomic64_set(&adc->gaps, 0);
		atomic64_set(&adc->published, 0);
		atomic64_set(&adc->discarded, 0);
			adc->max_isr_gap_us = 0;
		adc->lost = 0;
		return 0;

	default:
		return -ENOTTY;
	}
}

static const struct file_operations mp135_adc_fops = {
	.owner		= THIS_MODULE,
	.open		= mp135_adc_open,
	.release	= mp135_adc_release,
	.read		= mp135_adc_read,
	.poll		= mp135_adc_poll,
	.mmap		= mp135_adc_mmap,
	.unlocked_ioctl	= mp135_adc_ioctl,
	.compat_ioctl	= mp135_adc_ioctl,
	.llseek		= no_llseek,
};

/* ---- probe / remove ---------------------------------------------------- */

static int mp135_adc_parse_dt(struct mp135_adc *adc)
{
	struct device_node *np = adc->dev->of_node;
	u32 n = 0, i, val;
	int ret;

	ret = of_property_read_u32(np, "shuhe,block-bytes", &val);
	adc->block_bytes = ret ? MP135_ADC_DEFAULT_BLOCK_BYTES : val;

	ret = of_property_read_u32(np, "shuhe,ring-bytes", &adc->ring_bytes);
	if (ret)
		adc->ring_bytes = MP135_ADC_DEFAULT_RING_BYTES;

	/* Channel list; defaults to ADC1_INP0 (PC0 on this board). */
	n = of_property_count_u32_elems(np, "shuhe,channels");
	if (n <= 0) {
		adc->n_slots = 1;
		adc->slot[0] = 0;
	} else {
		if (n > MP135_MAX_SLOTS)
			return -EINVAL;
		adc->n_slots = n;
		for (i = 0; i < n; i++) {
			if (of_property_read_u32_index(np, "shuhe,channels", i,
						       &adc->slot[i]))
				return -EINVAL;
			if (adc->slot[i] > 18)
				return -EINVAL;
		}
	}

	if (of_property_read_u32(np, "shuhe,diff-mask", &val) == 0)
		adc->diff_mask = val & GENMASK(18, 0);
	else
		adc->diff_mask = 0;

	if (adc->ring_bytes > (4u << 20))
		return -EINVAL;

	return 0;
}

static int mp135_adc_probe(struct platform_device *pdev)
{
	struct mp135_adc *adc;
	struct resource *res;
	int ret;

	adc = devm_kzalloc(&pdev->dev, sizeof(*adc), GFP_KERNEL);
	if (!adc)
		return -ENOMEM;

	adc->dev = &pdev->dev;
	platform_set_drvdata(pdev, adc);
	spin_lock_init(&adc->lock);
	mutex_init(&adc->mtx);
	init_waitqueue_head(&adc->wq);
	atomic64_set(&adc->ovr, 0);
	atomic64_set(&adc->gaps, 0);
	atomic64_set(&adc->published, 0);
	atomic64_set(&adc->discarded, 0);

	adc->base = devm_platform_get_and_ioremap_resource(pdev, 0, &res);
	if (IS_ERR(adc->base))
		return PTR_ERR(adc->base);
	adc->base_phys = res->start;

	adc->clk_bus = devm_clk_get(&pdev->dev, "bus");
	if (IS_ERR(adc->clk_bus))
		return dev_err_probe(&pdev->dev, PTR_ERR(adc->clk_bus),
				     "missing bus clock\n");

	adc->clk_adc = devm_clk_get(&pdev->dev, "adc");
	if (IS_ERR(adc->clk_adc))
		return dev_err_probe(&pdev->dev, PTR_ERR(adc->clk_adc),
				     "missing adc kernel clock\n");

	adc->rst = devm_reset_control_get_optional_exclusive(&pdev->dev, "adc");
	if (IS_ERR(adc->rst))
		return dev_err_probe(&pdev->dev, PTR_ERR(adc->rst),
				     "reset control\n");

	adc->vref = devm_regulator_get_optional(&pdev->dev, "vref");
	if (IS_ERR(adc->vref)) {
		if (PTR_ERR(adc->vref) != -ENODEV)
			return dev_err_probe(&pdev->dev, PTR_ERR(adc->vref),
					     "vref regulator\n");
		adc->vref = NULL;
		adc->vref_mv = 3300;
	} else {
		adc->vref_mv = regulator_get_voltage(adc->vref) / 1000;
	}

	ret = mp135_adc_parse_dt(adc);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "bad DT properties\n");

	adc->ring_alloc = adc->ring_bytes;
	adc->buf = dma_alloc_coherent(&pdev->dev,
				      adc->ring_bytes + PAGE_SIZE,
				      &adc->buf_dma, GFP_KERNEL);
	if (!adc->buf)
		return -ENOMEM;
	adc->ctrl = adc->buf;
	adc->ring = (u8 *)adc->buf + PAGE_SIZE;

	adc->dma = dma_request_chan(&pdev->dev, "rx");
	if (IS_ERR(adc->dma)) {
		ret = PTR_ERR(adc->dma);
		if (ret == -EPROBE_DEFER)
			goto err_buf;
		dev_err_probe(&pdev->dev, ret, "DMA channel\n");
		goto err_buf;
	}

	/*
	 * Resolve geometry + rate once so that GET_CAPS/the control page are
	 * meaningful even before the first SET_CONFIG.
	 */
	ret = mp135_adc_apply_config(adc, adc->n_slots, adc->slot, 0,
				     adc->block_bytes, adc->ring_bytes);
	if (ret) {
		dev_err(&pdev->dev,
			"bad configuration (block=%u ring=%u ch=%u): %d\n",
			adc->block_bytes, adc->ring_bytes, adc->n_slots, ret);
		goto err_dma;
	}

	mp135_adc_ctrl_init(adc);

	{
		int id = of_alias_get_id(pdev->dev.of_node, "adc");

		scnprintf(adc->name, sizeof(adc->name), "mp135-adc%d",
			  id < 0 ? 0 : id);
	}
	adc->misc.name = adc->name;
	adc->misc.fops = &mp135_adc_fops;
	adc->misc.minor = MISC_DYNAMIC_MINOR;
	adc->misc.parent = &pdev->dev;
	ret = misc_register(&adc->misc);
	if (ret)
		goto err_dma;

	dev_info(&pdev->dev,
		 "%s: ch=%u block=%u ring=%u blocks=%u f_adc=%llu Hz fs=%llu Hz vref=%u mV\n",
		 adc->name, adc->n_slots, adc->block_bytes, adc->ring_bytes,
		 adc->n_blocks, adc->adc_hz, adc->rate_hz, adc->vref_mv);

	return 0;

err_dma:
	dma_release_channel(adc->dma);
err_buf:
	dma_free_coherent(&pdev->dev, adc->ring_alloc + PAGE_SIZE, adc->buf,
			  adc->buf_dma);
	return ret;
}

static int mp135_adc_remove(struct platform_device *pdev)
{
	struct mp135_adc *adc = platform_get_drvdata(pdev);

	mutex_lock(&adc->mtx);
	mp135_adc_stop_locked(adc);
	/*
	 * A mapped ring would become a dangling pointer the moment the coherent
	 * buffer is freed, so refuse to unload while the device is open.
	 */
	if (adc->open) {
		mutex_unlock(&adc->mtx);
		dev_err(&pdev->dev, "device still open, refusing to unload\n");
		return -EBUSY;
	}
	mutex_unlock(&adc->mtx);

	misc_deregister(&adc->misc);
	dma_release_channel(adc->dma);
	dma_free_coherent(&pdev->dev, adc->ring_alloc + PAGE_SIZE, adc->buf,
			  adc->buf_dma);
	return 0;
}

static const struct of_device_id mp135_adc_of_match[] = {
	{ .compatible = "shuhe,mp135-adc-stream" },
	{ }
};
MODULE_DEVICE_TABLE(of, mp135_adc_of_match);

static struct platform_driver mp135_adc_driver = {
	.probe = mp135_adc_probe,
	.remove = mp135_adc_remove,
	.driver = {
		.name = "mp135-adc-stream",
		.of_match_table = mp135_adc_of_match,
	},
};
module_platform_driver(mp135_adc_driver);

MODULE_AUTHOR("Shuhe Zhilian");
MODULE_DESCRIPTION("STM32MP135 ADC high-rate streaming device");
MODULE_LICENSE("GPL");
