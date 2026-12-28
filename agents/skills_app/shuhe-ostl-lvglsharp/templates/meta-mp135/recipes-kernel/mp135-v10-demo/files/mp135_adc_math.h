/* SPDX-License-Identifier: GPL-2.0 OR MIT */
/*
 * mp135_adc_math.h - pure arithmetic shared by the driver and host unit tests.
 *
 * No register access, no allocation, no kernel services: this file is compiled
 * into the module and also standalone by tests/test_math.c, so the numbers that
 * end up in the device tree and in the acceptance report are the same numbers
 * the kernel uses at run time.
 *
 * All formulas come from DS13483 Rev 7:
 *   tCONV = tS + 0.5 + N           (Table 79, "Total conversion time")
 *   tS    = 2.5, 6.5, 12.5, 24.5, 47.5, 92.5, 247.5, 640.5 ADC clocks
 *   fS    = 1 / tCONV
 *
 * Sampling times are carried in half-cycles (x2) so the 0.5 never gets rounded.
 */

#ifndef MP135_ADC_MATH_H
#define MP135_ADC_MATH_H

#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/math64.h>
/*
 * ARM32 has no 64/64 divide instruction, and the module linker refuses the
 * libgcc __aeabi_uldivmod helper.  div64_u64() is the exported kernel
 * replacement; on the host the plain operator is used.
 */
#define MP135_DIV_U64(n, d)	div64_u64((n), (d))
#else
#include <stdint.h>
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#define MP135_DIV_U64(n, d)	((u64)(n) / (u64)(d))
#endif

#define MP135_MATH_MAX_SMP	8

/* SMP register index -> tS * 2.  Index 0 is the 5 MS/s setting. */
static const u32 mp135_smp_ts_x2[MP135_MATH_MAX_SMP] = {
	5, 13, 25, 49, 95, 185, 495, 1281
};

/* (tS + 0.5 + N) * 2 for one scan slot. */
static inline u32 mp135_conv_x2(u32 smp_idx, u32 res_bits)
{
	if (smp_idx >= MP135_MATH_MAX_SMP)
		smp_idx = MP135_MATH_MAX_SMP - 1;
	return mp135_smp_ts_x2[smp_idx] + 1 + 2 * res_bits;
}

/*
 * Achieved sample rate over the whole scan sequence, in Hz.
 * A scan of n slots takes sum(conv_x2)/2 ADC clocks, so every channel in the
 * sequence is sampled at 1/scan_period and the aggregate stays f_adc/total.
 */
static inline u64 mp135_rate_hz(u64 adc_hz, const u32 *smp_idx, u32 n,
				u32 res_bits)
{
	u64 total_x2 = 0;
	u32 i;

	if (!adc_hz || !n || !smp_idx)
		return 0;

	for (i = 0; i < n; i++)
		total_x2 += mp135_conv_x2(smp_idx[i], res_bits);

	return MP135_DIV_U64(adc_hz * 2, total_x2);
}

/*
 * Highest rate reachable when every slot uses the same SMP index.
 * Returns 0 if adc_hz is 0.
 */
static inline u64 mp135_rate_max_hz(u64 adc_hz, u32 n, u32 res_bits)
{
	u32 smp[MP135_MATH_MAX_SMP] = { 0, 0, 0, 0, 0, 0, 0, 0 };

	if (n > MP135_MATH_MAX_SMP)
		return 0;
	return mp135_rate_hz(adc_hz, smp, n, res_bits);
}

/*
 * Pick the smallest SMP index (fastest) whose rate does not exceed max_rate.
 * Returns -1 when even the slowest setting is still too fast, i.e. the caller
 * asked for a rate this hardware cannot reach by slowing the sampler down.
 */
static inline int mp135_pick_smp(u64 adc_hz, u32 n, u32 res_bits,
				 u64 max_rate, u32 *smp_out)
{
	u32 smp[MP135_MATH_MAX_SMP];
	u32 i, j;
	u64 rate;

	if (!adc_hz || !n || n > MP135_MATH_MAX_SMP || !smp_out)
		return -1;

	for (i = 0; i < MP135_MATH_MAX_SMP; i++) {
		for (j = 0; j < n; j++)
			smp[j] = i;
		rate = mp135_rate_hz(adc_hz, smp, n, res_bits);
		if (rate <= max_rate) {
			for (j = 0; j < n; j++)
				smp_out[j] = i;
			return 0;
		}
	}
	return -1;
}

/* Bytes produced by one complete scan of n channels at 2 bytes per sample. */
static inline u32 mp135_frame_bytes(u32 n_channels)
{
	return n_channels * 2;
}

/*
 * Block geometry validation.  Returns 0 or a negative errno-ish code:
 *   -1 frame does not divide the block
 *   -2 block does not divide the ring
 *   -3 too many blocks for the metadata ring
 *   -4 block not a multiple of 64 bytes (cache line / DMA alignment)
 *   -5 fewer than two blocks (no room for the DMA double-buffer hand-off)
 */
static inline int mp135_check_geometry(u32 block_bytes, u32 ring_bytes,
				       u32 n_channels, u32 max_meta)
{
	u32 frame = mp135_frame_bytes(n_channels);
	u32 n_blocks;

	if (!frame || !block_bytes || block_bytes % frame)
		return -1;
	/* Alignment before divisibility: a misaligned block is the more useful
	 * diagnosis, and a 64-byte-aligned block is a prerequisite for the DMA
	 * cache-line hand-off anyway.
	 */
	if (block_bytes % 64)
		return -4;
	if (!ring_bytes || ring_bytes % block_bytes)
		return -2;
	n_blocks = ring_bytes / block_bytes;
	if (n_blocks < 2)
		return -5;
	if (n_blocks > max_meta)
		return -3;
	return 0;
}

/* Samples contained in one block (all channels counted). */
static inline u32 mp135_block_samples(u32 block_bytes)
{
	return block_bytes / 2;
}

/* Block duration in nanoseconds, rounded down. */
static inline u64 mp135_block_ns(u32 block_bytes, u64 rate_hz)
{
	if (!rate_hz)
		return 0;
	return MP135_DIV_U64((u64)mp135_block_samples(block_bytes) * 1000000000ULL, rate_hz);
}

/* Logical start timestamp of block seq, in ns since START. */
static inline u64 mp135_block_t_ns(u32 block_bytes, u64 rate_hz, u64 seq)
{
	u64 per_block;

	if (!rate_hz)
		return 0;
	per_block = (u64)mp135_block_samples(block_bytes) * 1000000000ULL;
	return MP135_DIV_U64(per_block, rate_hz) * seq;
}

/* Ring hold time in milliseconds: how long a stalled reader can be absorbed. */
static inline u32 mp135_ring_ms(u32 ring_bytes, u64 rate_hz)
{
	if (!rate_hz)
		return 0;
	return (u32)MP135_DIV_U64((u64)ring_bytes * 1000ULL, rate_hz * 2ULL);
}

#endif /* MP135_ADC_MATH_H */
