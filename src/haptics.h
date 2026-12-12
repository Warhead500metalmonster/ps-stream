// PS5 DualSense haptics DSP: frequency-split rumble analysis for standard gamepads and
// Catmull-Rom 4-channel upsampling for native DualSense USB audio haptics.
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define HAPTICS_DEFAULT_RATE 3000
#define HAPTICS_DUALSENSE_RATE 48000
#define HAPTICS_CROSSOVER_HZ 120.0f
#define HAPTICS_GATE_NORM 0.008f
#define HAPTICS_HIGH_GAIN 1.35f
#define HAPTICS_GAMMA 0.72f
#define HAPTICS_MOTOR_FLOOR 4500.0f
#define HAPTICS_RUMBLE_MS 50
#define HAPTICS_MAX_QUEUE_BYTES (HAPTICS_DUALSENSE_RATE * 4 * 2 * 50 / 1000)

typedef struct {
	uint32_t sample_rate;
	float lp_alpha, hp_alpha;
	float lp1_l, lp1_r, lp2_l, lp2_r;
	float hp1_l, hp1_r, hp2_l, hp2_r;
	float prev_in_l, prev_in_r, prev_hp1_l, prev_hp1_r;
	float hist_l[4], hist_r[4];
	double phase;
	bool primed;
} HapticsState;

static void haptics_state_reset(HapticsState *st)
{
	if(!st)
		return;
	st->lp1_l = st->lp1_r = st->lp2_l = st->lp2_r = 0.0f;
	st->hp1_l = st->hp1_r = st->hp2_l = st->hp2_r = 0.0f;
	st->prev_in_l = st->prev_in_r = st->prev_hp1_l = st->prev_hp1_r = 0.0f;
	memset(st->hist_l, 0, sizeof(st->hist_l));
	memset(st->hist_r, 0, sizeof(st->hist_r));
	st->phase = 0.0;
	st->primed = false;
}

static void haptics_state_init(HapticsState *st, uint32_t sample_rate)
{
	if(!st)
		return;
	if(sample_rate < 500 || sample_rate > 96000)
		sample_rate = HAPTICS_DEFAULT_RATE;
	st->sample_rate = sample_rate;
	float wc = 2.0f * 3.14159265358979323846f * HAPTICS_CROSSOVER_HZ / (float)sample_rate;
	st->lp_alpha = wc / (1.0f + wc);
	st->hp_alpha = 1.0f / (1.0f + wc);
	haptics_state_reset(st);
}

static uint16_t haptics_map_motor(float env_norm)
{
	if(env_norm <= HAPTICS_GATE_NORM)
		return 0;
	float x = (env_norm - HAPTICS_GATE_NORM) / (1.0f - HAPTICS_GATE_NORM);
	if(x < 0.0f)
		x = 0.0f;
	if(x > 1.0f)
		x = 1.0f;
	float curved = powf(x, HAPTICS_GAMMA);
	float mapped = HAPTICS_MOTOR_FLOOR + curved * (65535.0f - HAPTICS_MOTOR_FLOOR);
	if(mapped > 65535.0f)
		mapped = 65535.0f;
	return (uint16_t)(mapped + 0.5f);
}

static void haptics_analyze_frame(HapticsState *st, const int16_t *pcm, size_t stereo_frames, uint16_t *out_low, uint16_t *out_high)
{
	if(!st || !pcm || !stereo_frames)
	{
		if(out_low)
			*out_low = 0;
		if(out_high)
			*out_high = 0;
		return;
	}
	float low_sq = 0.0f, high_sq = 0.0f;
	float low_peak = 0.0f, high_peak = 0.0f;
	for(size_t i = 0; i < stereo_frames; i++)
	{
		float fl = (float)pcm[i * 2] / 32768.0f;
		float fr = (float)pcm[i * 2 + 1] / 32768.0f;
		st->lp1_l += st->lp_alpha * (fl - st->lp1_l);
		st->lp2_l += st->lp_alpha * (st->lp1_l - st->lp2_l);
		st->lp1_r += st->lp_alpha * (fr - st->lp1_r);
		st->lp2_r += st->lp_alpha * (st->lp1_r - st->lp2_r);

		st->hp1_l = st->hp_alpha * (st->hp1_l + fl - st->prev_in_l);
		st->prev_in_l = fl;
		st->hp2_l = st->hp_alpha * (st->hp2_l + st->hp1_l - st->prev_hp1_l);
		st->prev_hp1_l = st->hp1_l;

		st->hp1_r = st->hp_alpha * (st->hp1_r + fr - st->prev_in_r);
		st->prev_in_r = fr;
		st->hp2_r = st->hp_alpha * (st->hp2_r + st->hp1_r - st->prev_hp1_r);
		st->prev_hp1_r = st->hp1_r;

		low_sq += st->lp2_l * st->lp2_l + st->lp2_r * st->lp2_r;
		high_sq += st->hp2_l * st->hp2_l + st->hp2_r * st->hp2_r;
		float al = fabsf(st->lp2_l);
		float ar = fabsf(st->lp2_r);
		float ahl = fabsf(st->hp2_l);
		float ahr = fabsf(st->hp2_r);
		if(al > low_peak)
			low_peak = al;
		if(ar > low_peak)
			low_peak = ar;
		if(ahl > high_peak)
			high_peak = ahl;
		if(ahr > high_peak)
			high_peak = ahr;
	}
	float low_rms = sqrtf(low_sq / (2.0f * (float)stereo_frames));
	float high_rms = sqrtf(high_sq / (2.0f * (float)stereo_frames));
	float low_env = 0.70f * low_rms + 0.30f * low_peak;
	float high_env = (0.70f * high_rms + 0.30f * high_peak) * HAPTICS_HIGH_GAIN;
	if(out_low)
		*out_low = haptics_map_motor(low_env);
	if(out_high)
		*out_high = haptics_map_motor(high_env);
}

static int16_t haptics_catmull_rom(float p0, float p1, float p2, float p3, float t)
{
	float t2 = t * t;
	float t3 = t2 * t;
	float v = 0.5f * ((2.0f * p1) +
		(-p0 + p2) * t +
		(2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
		(-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
	if(v > 32767.0f)
		v = 32767.0f;
	if(v < -32768.0f)
		v = -32768.0f;
	return (int16_t)(v >= 0.0f ? v + 0.5f : v - 0.5f);
}

static size_t haptics_upsample_dualsense(HapticsState *st, const int16_t *pcm, size_t stereo_frames, int16_t *out_quad, size_t out_quad_cap)
{
	if(!st || !pcm || !stereo_frames || !out_quad || !out_quad_cap)
		return 0;
	uint32_t rate = st->sample_rate ? st->sample_rate : HAPTICS_DEFAULT_RATE;
	double step = (double)rate / (double)HAPTICS_DUALSENSE_RATE;
	size_t written = 0;
	for(size_t i = 0; i < stereo_frames; i++)
	{
		float l = (float)pcm[i * 2];
		float r = (float)pcm[i * 2 + 1];
		if(!st->primed)
		{
			for(int k = 0; k < 4; k++)
			{
				st->hist_l[k] = l;
				st->hist_r[k] = r;
			}
			st->primed = true;
			st->phase = 0.0;
		}
		else
		{
			st->hist_l[0] = st->hist_l[1];
			st->hist_l[1] = st->hist_l[2];
			st->hist_l[2] = st->hist_l[3];
			st->hist_l[3] = l;
			st->hist_r[0] = st->hist_r[1];
			st->hist_r[1] = st->hist_r[2];
			st->hist_r[2] = st->hist_r[3];
			st->hist_r[3] = r;
		}
		while(st->phase < 1.0 && written < out_quad_cap)
		{
			float t = (float)st->phase;
			out_quad[written * 4 + 0] = 0;
			out_quad[written * 4 + 1] = 0;
			out_quad[written * 4 + 2] = haptics_catmull_rom(st->hist_l[0], st->hist_l[1], st->hist_l[2], st->hist_l[3], t);
			out_quad[written * 4 + 3] = haptics_catmull_rom(st->hist_r[0], st->hist_r[1], st->hist_r[2], st->hist_r[3], t);
			written++;
			st->phase += step;
		}
		st->phase -= 1.0;
	}
	return written;
}
