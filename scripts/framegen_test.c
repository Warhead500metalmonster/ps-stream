// Measures frame generation (src/framegen.c) without a PS5: every second picture of a 60 a second clip is
// left out, made again from the two around it, and compared with the real one. Holding the older picture,
// which is what a screen shows without it, and simply blending the two are measured beside it.
// Usage: framegen_test <width> <height> <raw nv12 clip> [output nv12 or -] [30 a second nv12] [warp]
// Without a clip it draws its own scenes, and fails if a made picture isn't clearly closer than those two.
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/framegen.c"

static int W = 1280, H = 720;
static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static ID3D11Texture2D *upload, *readback;

static double psnr(const uint8_t *a, const uint8_t *b, size_t n)
{
	double s = 0;
	for(size_t i = 0; i < n; i++)
		s += (double)(a[i] - b[i]) * (a[i] - b[i]);
	return s ? 10 * log10(255.0 * 255.0 * n / s) : 99;
}

static void read_nv12(ID3D11Texture2D *t, uint8_t *out)
{
	D3D11_MAPPED_SUBRESOURCE m;
	ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)readback, (ID3D11Resource *)t);
	if(FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)readback, 0, D3D11_MAP_READ, 0, &m)))
		exit(2);
	for(int y = 0; y < H * 3 / 2; y++)
		memcpy(out + (size_t)y * W, (uint8_t *)m.pData + (size_t)y * m.RowPitch, W);
	ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)readback, 0);
}

static uint32_t hash(int x, int y, int s)
{
	uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)s * 2246822519u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return h ^ (h >> 16);
}

static double noise(double x, double y, int s)
{
	int xi = (int)floor(x), yi = (int)floor(y);
	double fx = x - xi, fy = y - yi, v[4];
	fx = fx * fx * (3 - 2 * fx);
	fy = fy * fy * (3 - 2 * fy);
	for(int i = 0; i < 4; i++)
		v[i] = (hash(xi + (i & 1), yi + (i >> 1), s) & 0xffff) / 65535.0;
	return (v[0] * (1 - fx) + v[1] * fx) * (1 - fy) + (v[2] * (1 - fx) + v[3] * fx) * fy;
}

static double ground(double x, double y, int s) { return noise(x / 90, y / 90, s) * 0.5 + noise(x / 17, y / 17, s + 1) * 0.3 + noise(x / 5, y / 5, s + 2) * 0.2; }

// A textured background that moves, two things in front moving their own way, and a map that stands still
static void plain(uint8_t *f, int kind, double t)
{
	double bx = kind == 0 ? t * 6 : kind == 1 ? t * 26 : kind == 2 ? 0 : t * 4, by = kind == 0 ? t * 1.5 : kind == 1 ? t * 3 : 0;
	double zoom = kind == 3 ? 1 + t * 0.006 : 1;
	for(int y = 0; y < H; y++)
		for(int x = 0; x < W; x++)
		{
			double px = (x - W / 2) / zoom + W / 2 + bx, py = (y - H / 2) / zoom + H / 2 + by, v = 0.15 + 0.7 * ground(px, py, 7);
			double cx = W * 0.3 + t * 9, cy = H * 0.5 + 40 * sin(t * 0.12);
			if((x - cx) * (x - cx) + (y - cy) * (y - cy) < 110 * 110)
				v = 0.1 + 0.8 * ground(x - cx, y - cy, 31);
			double rx = W * 0.8 - t * 7;
			if(x > rx && x < rx + 150 && y > H * 0.55 && y < H * 0.9)
				v = 0.05 + 0.6 * ground(x - rx, y, 57);
			if(x > 40 && x < 260 && y > H - 220 && y < H - 40)
				v = ((x / 12 + y / 12) & 1) ? 0.85 : 0.2;
			f[(size_t)y * W + x] = (uint8_t)(16 + 219 * v);
		}
}

// Closer to a game: a street driven along while the view turns, with house fronts, lamp posts, wires, a car
// ahead and a score on top; a fence passing in front of a moving view; and a street light that flashes
static void put(uint8_t *f, int x, int y, double v, double a)
{
	if(x < 0 || y < 0 || x >= W || y >= H || a <= 0)
		return;
	uint8_t *p = f + (size_t)y * W + x;
	*p = (uint8_t)(*p + (16 + 219 * v - *p) * (a > 1 ? 1 : a) + 0.5);
}

static void bar(uint8_t *f, double x0, double x1, double y0, double y1, double v)
{
	for(int y = (int)floor(y0); y <= (int)y1; y++)
		for(int x = (int)floor(x0); x <= (int)x1; x++)
			put(f, x, y, v, fmax(0, fmin(x + 1, x1) - fmax(x, x0)) * fmax(0, fmin(y + 1, y1) - fmax(y, y0)));
}

static void letters(uint8_t *f, int x, int y, int n, int s)
{
	for(int c = 0; c < n; c++)
		for(int j = 0; j < 7; j++)
			for(int i = 0; i < 5; i++)
				if(hash(c * 5 + i, j, s) & 1)
					bar(f, x + c * 14 + i * 2, x + c * 14 + i * 2 + 2, y + j * 2, y + j * 2 + 2, 0.97);
}

static void street(uint8_t *f, int kind, double t)
{
	double cz = t * 0.28, yaw = 0.22 * sin(t * 0.045), focal = W * 0.75, c = cos(yaw), s = sin(yaw), light = kind == 6 ? 1 + 0.35 * sin(t * 0.5) : 1;
	for(int y = 0; y < H; y++)
		for(int x = 0; x < W; x++)
		{
			double rx = (x + 0.5 - W / 2) / focal, ry = (H * 0.45 - y - 0.5) / focal, dx = rx * c + s, dz = c - rx * s, v, best = 1e9;
			double sky = 0.75 + 0.15 * noise((x + yaw * focal) / 160, y / 60.0, 3), haze;
			v = sky;
			if(ry < -1e-4)
			{
				double d = 1.6 / -ry, gx = dx * d, gz = dz * d + cz, fade = 1 / (1 + d * 0.06);
				best = d;
				v = 0.28 + (noise(gx * 9, gz * 9, 11) - 0.5) * 0.3 * fade + (noise(gx, gz, 12) - 0.5) * 0.15;
				if(fabs(gx) < 0.12 && fmod(gz, 4) < 2)
					v = 0.8;
				if(fabs(gx) > 4.5)
					v = 0.5 + (noise(gx * 6, gz * 6, 13) - 0.5) * 0.3 * fade;
			}
			if(fabs(dx) > 1e-4)
			{
				double d = 7 / fabs(dx), wy = 1.6 + ry * d, wz = dz * d + cz;
				if(d < best && dz > -0.5 && wy < 7 + 5 * noise(floor(wz / 9), 0, 14 + (dx > 0)))
				{
					double fade = 1 / (1 + d * d * 0.004), u = wz - floor(wz / 2) * 2, h = wy - floor(wy / 2.6) * 2.6;
					double tone = 0.35 + 0.35 * noise(floor(wz / 9), 3, 15 + (dx > 0));
					best = d;
					v = tone + (noise(wz * 7, wy * 7, 16) - 0.5) * 0.25 * fade;
					if(u > 0.6 && u < 1.4 && h > 0.9 && h < 2.1)
						v = tone + (0.12 + 0.2 * noise(floor(wz / 2), floor(wy / 2.6), 17) - tone) * fmin(1, 30 / d);
				}
			}
			haze = best > 1e8 ? 1 : 1 - exp(-best * 0.012);
			f[(size_t)y * W + x] = (uint8_t)(16 + 219 * fmin(1, fmax(0, (v + (sky - v) * haze) * light)));
		}
	for(int i = 14; i >= 0; i--) // lamp posts, far ones first
		for(int side = -1; side <= 1; side += 2)
		{
			double z = (floor(cz / 8) + i) * 8 + 4 - cz, x = side * 5.2, pz = z * c + x * s, px = x * c - z * s;
			if(pz < 0.6)
				continue;
			double sx = W / 2 + px / pz * focal, hy = H * 0.45, r = 0.06 / pz * focal;
			bar(f, sx - r, sx + r, hy - 4.4 / pz * focal, hy + 1.6 / pz * focal, 0.12);
			bar(f, sx - r * (side > 0 ? 16 : 1), sx + r * (side > 0 ? 1 : 16), hy - 4.5 / pz * focal, hy - 4.35 / pz * focal, 0.12);
		}
	for(int k = 0; k < 3; k++) // wires across the sky
		for(int x = 0; x < W; x++)
		{
			double wy = 40 + k * 17 + 24 * sin((x + yaw * focal) / 210.0) + x * 0.05;
			bar(f, x, x + 1, wy, wy + 1.4, 0.1);
		}
	double kx = W * 0.5 + 70 * sin(t * 0.09), ky = H * 0.62;
	for(int y = (int)ky; y < ky + 120; y++)
		for(int x = (int)kx - 90; x < kx + 90; x++)
			put(f, x, y, 0.15 + 0.5 * noise((x - kx) / 14, (y - ky) / 9, 21) + ((y - ky) > 50 && (y - ky) < 64 && fabs(x - kx) > 55 ? 0.35 : 0), fmin(1, fmin(x + 1 - (kx - 90), kx + 90 - x)));
	if(kind == 5)
		for(int i = -1; i < 40; i++)
		{
			double fx = i * 44 - fmod(t * 7, 44);
			bar(f, fx, fx + 6, H * 0.35, H, 0.08);
		}
	if(kind == 5)
		bar(f, 0, W, H * 0.42, H * 0.42 + 6, 0.08);
	letters(f, W - 230, 30, 14, 5);
	letters(f, W - 230, 52, 10, 6);
	letters(f, 60, H - 34, 12, 7);
	for(int y = -80; y <= 80; y++)
		for(int x = -80; x <= 80; x++)
			if(x * x + y * y < 78 * 78)
				put(f, 150 + x, H - 140 + y, 0.25 + 0.5 * ((int)floor((x + t * 0.6 + 400) / 23) % 2 == 0), 0.75);
}

static void scene(uint8_t *f, int kind, double t)
{
	(kind < 4 ? plain : street)(f, kind, t);
	uint8_t *c = f + (size_t)W * H;
	for(int y = 0; y < H / 2; y++)
		for(int x = 0; x < W / 2; x++)
		{
			int l = f[(size_t)(y * 2) * W + x * 2];
			c[(size_t)y * W + x * 2] = (uint8_t)(150 - l / 5);
			c[(size_t)y * W + x * 2 + 1] = (uint8_t)(110 + l / 6);
		}
}

// How far off the worst twentieth of the picture is, in 16x16 pieces: smears and torn edges are small
static int by_size(const void *a, const void *b) { return (*(const double *)a < *(const double *)b) - (*(const double *)a > *(const double *)b); }
static double worst_parts(const uint8_t *a, const uint8_t *b)
{
	static double part[65536];
	int n = 0;
	for(int y = 0; y + 16 <= H; y += 16)
		for(int x = 0; x + 16 <= W; x += 16, n++)
		{
			part[n] = 0;
			for(int j = 0; j < 16; j++)
				for(int i = 0; i < 16; i++)
				{
					int d = a[(size_t)(y + j) * W + x + i] - b[(size_t)(y + j) * W + x + i];
					part[n] += d * d / 256.0;
				}
		}
	qsort(part, n, sizeof(part[0]), by_size);
	double sum = 0;
	for(int i = 0; i < n / 20; i++)
		sum += part[i];
	return sum ? 10 * log10(255.0 * 255.0 * (n / 20) / sum) : 99;
}

typedef struct { double made, held, mixed, worst, parts; int n; } Score;

// With `sent`, the pictures to work from come out of that clip of 30 a second instead, as the encoder left them
// Two pictures between every two, at a quarter and three quarters of the way, against the scene at those times
static bool other_times(FrameGen *fg, int kind, const char *name)
{
	size_t n = (size_t)W * H * 3 / 2;
	uint8_t *a = malloc(n), *b = malloc(n), *real = malloc(n), *made = malloc(n);
	double worst = 99, held = 0;
	framegen_forget(fg);
	scene(a, kind, 4);
	scene(b, kind, 6);
	for(int i = 0; i < 2; i++)
	{
		ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)upload, 0, NULL, i ? b : a, W, 0);
		framegen_push(fg, upload, 0, W, H);
	}
	for(int i = 0; i < 2; i++)
	{
		scene(real, kind, i ? 5.5 : 4.5);
		ID3D11Texture2D *t = framegen_make(fg, i ? 0.75f : 0.25f);
		if(!t)
			return printf("FAIL no picture at another time\n"), false;
		read_nv12(t, made);
		double m = psnr(made, real, (size_t)W * H), h = psnr(i ? b : a, real, (size_t)W * H);
		worst = m < worst ? m : worst;
		held = h > held ? h : held;
	}
	free(a);
	free(b);
	free(real);
	free(made);
	bool ok = worst > held + 3;
	printf("%s %s, a quarter and three quarters of the way: made %.2f dB at worst, nearest %.2f\n", ok ? "ok  " : "FAIL", name, worst, held);
	return ok;
}

static bool measure(FrameGen *fg, FILE *clip, FILE *sent, int kind, int pictures, FILE *out, Score *s)
{
	size_t n = (size_t)W * H * 3 / 2;
	uint8_t *p[3], *made = malloc(n), *mix = malloc(n);
	for(int i = 0; i < 3; i++)
		p[i] = malloc(n);
	memset(s, 0, sizeof(*s));
	s->worst = 99;
	framegen_forget(fg);
	bool ok = true;
	for(int i = 0; i < pictures; i++)
	{
		uint8_t *f = p[i % 3];
		if(clip ? fread(f, 1, n, clip) != n : (scene(f, kind, i), false))
			break;
		if(i & 1)
			continue;
		if(sent && fread(f, 1, n, sent) != n)
			break;
		ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)upload, 0, NULL, f, W, 0);
		if(!(ok = framegen_push(fg, upload, 0, W, H)))
			break;
		ID3D11Texture2D *t = framegen_make(fg, 0.5f);
		if(!t)
			continue;
		read_nv12(t, made);
		const uint8_t *a = p[(i + 1) % 3], *real = p[(i + 2) % 3];
		for(size_t k = 0; k < n; k++)
			mix[k] = (uint8_t)((a[k] + f[k] + 1) / 2);
		double m = psnr(made, real, (size_t)W * H);
		s->made += m;
		s->parts += worst_parts(made, real);
		s->held += psnr(a, real, (size_t)W * H);
		s->mixed += psnr(mix, real, (size_t)W * H);
		if(m < s->worst)
			s->worst = m;
		s->n++;
		if(out)
			fwrite(a, 1, n, out), fwrite(made, 1, n, out);
	}
	for(int i = 0; i < 3; i++)
		free(p[i]);
	free(made);
	free(mix);
	if(!ok || !s->n)
	{
		printf("FAIL frame generation: %s\n", fg->error[0] ? fg->error : "no pictures");
		return false;
	}
	s->made /= s->n;
	s->parts /= s->n;
	s->held /= s->n;
	s->mixed /= s->n;
	return true;
}

int main(int argc, char **argv)
{
	bool warp = argc > 1 && strcmp(argv[argc - 1], "warp") == 0;
	argc -= warp;
	if(argc > 2)
		W = atoi(argv[1]), H = atoi(argv[2]);
	if(FAILED(D3D11CreateDevice(NULL, warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx)))
		return printf("FAIL no graphics device\n"), 1;
	D3D11_TEXTURE2D_DESC td = { .Width = W, .Height = H, .MipLevels = 1, .ArraySize = 1, .Format = DXGI_FORMAT_NV12, .SampleDesc = { 1, 0 }, .BindFlags = D3D11_BIND_SHADER_RESOURCE };
	if(FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &upload)))
		return printf("FAIL no NV12 textures\n"), 1;
	td.Usage = D3D11_USAGE_STAGING;
	td.BindFlags = 0;
	td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	if(FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &readback)))
		return printf("FAIL no readable NV12 textures\n"), 1;
	FrameGen fg;
	if(!framegen_open(&fg, dev, ctx))
		return printf("FAIL %s\n", fg.error), 1;
	int bad = 0;
	Score s;
	static const char *const names[] = { "slow pan", "fast turn", "still view", "driving forward", "street", "fence", "flashing light" };
	if(argc > 3 && strcmp(argv[3], "draw") == 0) // <w> <h> draw <kind> <file>: a scene as a clip, to encode
	{
		uint8_t *f = malloc((size_t)W * H * 3 / 2);
		FILE *out = argc > 5 ? fopen(argv[5], "wb") : NULL;
		for(int i = 0; out && i < 50; i++)
			scene(f, atoi(argv[4]), i), fwrite(f, 1, (size_t)W * H * 3 / 2, out);
		return out ? fclose(out) : 1;
	}
	if(argc > 3)
	{
		FILE *clip = fopen(argv[3], "rb"), *out = argc > 4 && strcmp(argv[4], "-") ? fopen(argv[4], "wb") : NULL, *sent = argc > 5 ? fopen(argv[5], "rb") : NULL;
		if(!clip || !measure(&fg, clip, sent, 0, 100000, out, &s))
			return 1;
		printf("made %.2f dB (worst %.2f, worst parts %.2f), held %.2f, blended %.2f, %.2f ms on the card\n", s.made, s.worst, s.parts, s.held, s.mixed, fg.gpu_ms);
		if(out)
			fclose(out);
	}
	else
		for(int k = 0; k < 7; k++)
		{
			// The street's posts and wires hide and show things no method can know, so less is asked there
			double more = k < 4 ? 3 : 2;
			bool ok = measure(&fg, NULL, NULL, k, warp ? 7 : 25, NULL, &s) && s.made > s.held + more && s.made > s.mixed + more;
			printf("%s %s: made %.2f dB (worst %.2f, worst parts %.2f), held %.2f, blended %.2f, %.2f ms on the card\n", ok ? "ok  " : "FAIL", names[k], s.made, s.worst, s.parts, s.held, s.mixed, fg.gpu_ms);
			bad += !ok;
			if(k == 0 || k == 1 || k == 3)
				bad += !other_times(&fg, k, names[k]);
		}
	framegen_close(&fg);
	return bad != 0;
}
