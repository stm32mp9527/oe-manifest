// SPDX-License-Identifier: GPL-2.0
/*
 * snd-pwm-dac - stereo PWM DAC ALSA driver for MP13xSIP V10.
 *
 * Left  : PF9  / TIM14_CH1 / CN1 pin 27 / hardware AF9
 * Right : PC8  / TIM3_CH3  / CN1 pin 36 / hardware AF2
 *
 * The two timers run at a 240kHz carrier (ARR=868, PSC=0).  A 48kHz
 * hrtimer reads one S16 stereo frame from the ALSA buffer and updates
 * the two CCR registers.  An external RC low-pass filter removes the
 * carrier and recovers the audio waveform.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/io.h>
#include <linux/clk.h>
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/preempt.h>
#include <linux/spinlock.h>
#include <linux/dma-mapping.h>
#include <sound/core.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>

#define TIM_CR1		0x00
#define TIM_EGR		0x14
#define TIM_CCMR1	0x18
#define TIM_CCMR2	0x1c
#define TIM_CCER	0x20
#define TIM_PSC		0x28
#define TIM_ARR		0x2c
#define TIM_CCR1	0x34
#define TIM_CCR3	0x3c

#define TIM_CR1_CEN	BIT(0)
#define TIM_CR1_ARPE	BIT(7)
#define TIM_EGR_UG	BIT(0)
#define TIM_CCER_CC1E	BIT(0)
#define TIM_CCER_CC3E	BIT(8)
#define TIM_CCMR_PE	BIT(3)
#define TIM_CCMR_M1	(BIT(6) | BIT(5))	/* PWM mode 1 */

#define PWM_ARR		868		/* ~240kHz carrier */
#define PWM_MID		(PWM_ARR / 2)

struct pwm_dac {
	struct device *dev;
	struct snd_card *card;
	struct snd_pcm *pcm;
	struct snd_pcm_substream *substream;

	void __iomem *left_base;
	void __iomem *right_base;
	struct clk *left_clk;
	struct clk *right_clk;

	struct hrtimer timer;
	ktime_t period_ktime;
	unsigned int rate;
	unsigned int channels;
	unsigned int buffer_size;
	unsigned int period_size;
	unsigned long hw_ptr;
	bool running;
	u32 lfsr;
	s32 err_l, err_r;
	spinlock_t lock;
};

static const struct snd_pcm_hardware pwm_dac_hw = {
	.info		= SNDRV_PCM_INFO_INTERLEAVED |
			  SNDRV_PCM_INFO_BLOCK_TRANSFER,
	.formats	= SNDRV_PCM_FMTBIT_S16_LE,
	.rates		= SNDRV_PCM_RATE_16000 | SNDRV_PCM_RATE_48000,
	.rate_min	= 16000,
	.rate_max	= 48000,
	.channels_min	= 2,
	.channels_max	= 2,
	.buffer_bytes_max = 256 * 1024,
	.period_bytes_min = 1024,
	.period_bytes_max = 64 * 1024,
	.periods_min	= 2,
	.periods_max	= 8,
};

static void pwm_dac_config(struct pwm_dac *dac)
{
	/* Left: TIM14 CH1 */
	writel(0, dac->left_base + TIM_CR1);
	writel(0, dac->left_base + TIM_PSC);
	writel(PWM_ARR, dac->left_base + TIM_ARR);
	writel(PWM_MID, dac->left_base + TIM_CCR1);
	writel(TIM_CCMR_PE | TIM_CCMR_M1, dac->left_base + TIM_CCMR1);
	writel(TIM_CCER_CC1E, dac->left_base + TIM_CCER);
	writel(TIM_EGR_UG, dac->left_base + TIM_EGR);
	writel(TIM_CR1_ARPE | TIM_CR1_CEN, dac->left_base + TIM_CR1);

	/* Right: TIM3 CH3 */
	writel(0, dac->right_base + TIM_CR1);
	writel(0, dac->right_base + TIM_PSC);
	writel(PWM_ARR, dac->right_base + TIM_ARR);
	writel(PWM_MID, dac->right_base + TIM_CCR3);
	writel(TIM_CCMR_PE | TIM_CCMR_M1, dac->right_base + TIM_CCMR2);
	writel(TIM_CCER_CC3E, dac->right_base + TIM_CCER);
	writel(TIM_EGR_UG, dac->right_base + TIM_EGR);
	writel(TIM_CR1_ARPE | TIM_CR1_CEN, dac->right_base + TIM_CR1);
}

static u32 pwm_dac_quant(struct pwm_dac *dac, s16 sample, s32 *err)
{
	u32 u = (u16)(sample ^ 0x8000);
	s32 target = (s32)(((u64)u * PWM_ARR * 256) >> 16);
	/* TPDF-ish dither in Q8 duty units, plus first-order error feedback. */
	dac->lfsr = dac->lfsr * 1664525u + 1013904223u;
	s32 dither = (s32)(dac->lfsr >> 24) - 128;
	s32 shaped = target + *err + dither;
	s32 q = (shaped + 128) >> 8;
	if (q < 0) q = 0;
	if (q >= PWM_ARR) q = PWM_ARR - 1;
	*err = shaped - (q << 8);
	return (u32)q;
}

static enum hrtimer_restart pwm_dac_timer(struct hrtimer *t)
{
	struct pwm_dac *dac = container_of(t, struct pwm_dac, timer);
	struct snd_pcm_substream *substream = dac->substream;
	struct snd_pcm_runtime *runtime;
	unsigned long flags;
	bool elapsed = false;
	u32 dl = PWM_MID, dr = PWM_MID;

	if (!dac->running || !substream)
		return HRTIMER_NORESTART;

	runtime = substream->runtime;
	if (!runtime || !runtime->dma_area) {
		/* Keep the 48 kHz cadence based on the previous expiry; if a
		 * callback was late, the next one fires immediately and catches up. */
		hrtimer_forward_now(t, dac->period_ktime);
		return HRTIMER_RESTART;
	}

	spin_lock_irqsave(&dac->lock, flags);
	if (runtime->status->state == SNDRV_PCM_STATE_RUNNING) {
		unsigned int frame_bytes = runtime->channels * 2;
		unsigned int frame = dac->hw_ptr;
		s16 *p = (s16 *)(runtime->dma_area + frame * frame_bytes);
		s16 l = p[0];
		s16 r = runtime->channels > 1 ? p[1] : p[0];

		dl = pwm_dac_quant(dac, l, &dac->err_l);
		dr = pwm_dac_quant(dac, r, &dac->err_r);

		dac->hw_ptr++;
		if (dac->hw_ptr >= runtime->buffer_size)
			dac->hw_ptr = 0;
		if (dac->hw_ptr % runtime->period_size == 0)
			elapsed = true;
	}
	writel(dl, dac->left_base + TIM_CCR1);
	writel(dr, dac->right_base + TIM_CCR3);
	spin_unlock_irqrestore(&dac->lock, flags);

	if (elapsed)
		snd_pcm_period_elapsed(substream);

	/* snd_pcm_period_elapsed() may detect an XRUN and call trigger(STOP)
	 * from inside this hrtimer callback.  trigger(STOP) clears running;
	 * never restart the timer in that case. */
	if (!dac->running)
		return HRTIMER_NORESTART;

	{
		/* Preserve the exact sample cadence: if a callback was a little
		 * late, schedule from the previous expiry so the next interrupt
		 * catches up immediately instead of silently dropping time.  Cap
		 * catch-up at 8 periods to avoid an interrupt storm after a long
		 * stall. */
		ktime_t exp = hrtimer_get_expires(t);
		ktime_t now = ktime_get();
		s64 period_ns = ktime_to_ns(dac->period_ktime);
		s64 late_ns = ktime_to_ns(ktime_sub(now, exp));
		if (late_ns > 8 * period_ns)
			hrtimer_forward_now(t, dac->period_ktime);
		else
			hrtimer_forward(t, exp, dac->period_ktime);
	}
	return HRTIMER_RESTART;
}

static int pwm_dac_open(struct snd_pcm_substream *substream)
{
	struct pwm_dac *dac = snd_pcm_substream_chip(substream);
	struct snd_pcm_runtime *runtime = substream->runtime;

	runtime->hw = pwm_dac_hw;
	dac->substream = substream;
	return 0;
}

static int pwm_dac_close(struct snd_pcm_substream *substream)
{
	struct pwm_dac *dac = snd_pcm_substream_chip(substream);

	dac->running = false;
	hrtimer_cancel(&dac->timer);
	dac->substream = NULL;
	return 0;
}

static int pwm_dac_hw_params(struct snd_pcm_substream *substream,
			     struct snd_pcm_hw_params *hw_params)
{
	struct pwm_dac *dac = snd_pcm_substream_chip(substream);
	int ret;

	ret = snd_pcm_lib_malloc_pages(substream, params_buffer_bytes(hw_params));
	if (ret < 0)
		return ret;

	dac->rate = params_rate(hw_params);
	dac->channels = params_channels(hw_params);
	dac->buffer_size = params_buffer_size(hw_params);
	dac->period_size = params_period_size(hw_params);
	dac->period_ktime = ktime_set(0, 1000000000 / dac->rate);

	return 0;
}

static int pwm_dac_hw_free(struct snd_pcm_substream *substream)
{
	return snd_pcm_lib_free_pages(substream);
}

static int pwm_dac_prepare(struct snd_pcm_substream *substream)
{
	struct pwm_dac *dac = snd_pcm_substream_chip(substream);

	dac->hw_ptr = 0;
	dac->running = false;
	dac->err_l = dac->err_r = 0;
	dac->lfsr = 0x12345678u;
	pwm_dac_config(dac);
	return 0;
}

static int pwm_dac_trigger(struct snd_pcm_substream *substream, int cmd)
{
	struct pwm_dac *dac = snd_pcm_substream_chip(substream);

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
		if (!dac->running) {
			dac->err_l = dac->err_r = 0;
			dac->running = true;
			hrtimer_start(&dac->timer, dac->period_ktime,
				      HRTIMER_MODE_REL);
		}
		return 0;
	case SNDRV_PCM_TRIGGER_STOP:
		dac->running = false;
		dac->err_l = dac->err_r = 0;
		/* An XRUN detected inside pwm_dac_timer() calls trigger(STOP)
		 * from hard-irq context.  hrtimer_cancel() would spin forever
		 * waiting for the currently running callback to finish, hard
		 * locking the CPU with interrupts disabled.  The callback sees
		 * running == false and returns HRTIMER_NORESTART. */
		if (!in_interrupt())
			hrtimer_cancel(&dac->timer);
		writel(PWM_MID, dac->left_base + TIM_CCR1);
		writel(PWM_MID, dac->right_base + TIM_CCR3);
		return 0;
	default:
		return -EINVAL;
	}
}

static snd_pcm_uframes_t pwm_dac_pointer(struct snd_pcm_substream *substream)
{
	struct pwm_dac *dac = snd_pcm_substream_chip(substream);

	return dac->hw_ptr;
}

static const struct snd_pcm_ops pwm_dac_ops = {
	.open		= pwm_dac_open,
	.close		= pwm_dac_close,
	.ioctl		= snd_pcm_lib_ioctl,
	.hw_params	= pwm_dac_hw_params,
	.hw_free	= pwm_dac_hw_free,
	.prepare	= pwm_dac_prepare,
	.trigger	= pwm_dac_trigger,
	.pointer	= pwm_dac_pointer,
};

static int pwm_dac_probe(struct platform_device *pdev)
{
	struct pwm_dac *dac;
	struct snd_card *card;
	struct snd_pcm *pcm;
	int ret;

	dac = devm_kzalloc(&pdev->dev, sizeof(*dac), GFP_KERNEL);
	if (!dac)
		return -ENOMEM;

	dac->dev = &pdev->dev;
	dac->left_base = devm_platform_ioremap_resource_byname(pdev, "left");
	if (IS_ERR(dac->left_base))
		return PTR_ERR(dac->left_base);
	dac->right_base = devm_platform_ioremap_resource_byname(pdev, "right");
	if (IS_ERR(dac->right_base))
		return PTR_ERR(dac->right_base);

	dac->left_clk = devm_clk_get(&pdev->dev, "left");
	if (IS_ERR(dac->left_clk))
		return PTR_ERR(dac->left_clk);
	dac->right_clk = devm_clk_get(&pdev->dev, "right");
	if (IS_ERR(dac->right_clk))
		return PTR_ERR(dac->right_clk);

	ret = clk_prepare_enable(dac->left_clk);
	if (ret)
		return ret;
	ret = clk_prepare_enable(dac->right_clk);
	if (ret) {
		clk_disable_unprepare(dac->left_clk);
		return ret;
	}

	ret = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(32));
	if (ret) {
		dev_warn(&pdev->dev, "DMA mask not set: %d\n", ret);
	}

	spin_lock_init(&dac->lock);
	hrtimer_init(&dac->timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	dac->timer.function = pwm_dac_timer;

	ret = snd_card_new(&pdev->dev, -1, "PWMDAC", THIS_MODULE, 0, &card);
	if (ret < 0)
		goto err_clk;

	ret = snd_pcm_new(card, "PWM DAC", 0, 1, 0, &pcm);
	if (ret < 0)
		goto err_card;

	pcm->private_data = dac;
	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_PLAYBACK, &pwm_dac_ops);

	strscpy(card->driver, "pwm-dac", sizeof(card->driver));
	strscpy(card->shortname, "STM32 PWM DAC", sizeof(card->shortname));
	snprintf(card->longname, sizeof(card->longname),
		 "STM32 PWM DAC (TIM3 CH3 right / TIM14 CH1 left)");

	snd_pcm_lib_preallocate_pages_for_all(pcm, SNDRV_DMA_TYPE_DEV,
					      &pdev->dev, 64 * 1024,
					      256 * 1024);

	ret = snd_card_register(card);
	if (ret < 0)
		goto err_card;

	dac->card = card;
	dac->pcm = pcm;
	platform_set_drvdata(pdev, dac);

	dev_info(&pdev->dev, "PWM DAC registered: left TIM14/PF9, right TIM3/PC8\n");
	return 0;

err_card:
	snd_card_free(card);
err_clk:
	clk_disable_unprepare(dac->right_clk);
	clk_disable_unprepare(dac->left_clk);
	return ret;
}

static int pwm_dac_remove(struct platform_device *pdev)
{
	struct pwm_dac *dac = platform_get_drvdata(pdev);

	if (!dac)
		return 0;

	dac->running = false;
	hrtimer_cancel(&dac->timer);
	snd_card_free(dac->card);
	clk_disable_unprepare(dac->right_clk);
	clk_disable_unprepare(dac->left_clk);
	return 0;
}

static const struct of_device_id pwm_dac_of_match[] = {
	{ .compatible = "demo,stm32-pwm-dac" },
	{ }
};
MODULE_DEVICE_TABLE(of, pwm_dac_of_match);

static struct platform_driver pwm_dac_driver = {
	.probe = pwm_dac_probe,
	.remove = pwm_dac_remove,
	.driver = {
		.name = "stm32-pwm-dac",
		.of_match_table = pwm_dac_of_match,
	},
};
module_platform_driver(pwm_dac_driver);

MODULE_DESCRIPTION("Stereo PWM DAC ALSA driver for MP13xSIP V10");
MODULE_AUTHOR("OpenCode demo");
MODULE_LICENSE("GPL v2");
