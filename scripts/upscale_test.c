// Measures the enlarging (src/ai.c, src/fsr.c) without a PS5: a picture that was made smaller, and compressed
// if wanted, is enlarged again and compared with the original.
// Usage: upscale_test <w> <h> <small grey picture> <big w> <big h> <original> [output grey] [warp]
// Without pictures it draws its own, and fails if the network isn't clearly closer than a plain enlargement.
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
#include "../src/ai.c"
#include "../src/fsr.c"

static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;

static double psnr(const uint8_t *a, const uint8_t *b, int w, int h)
{
	double s = 0;
	int n = 0;
	for(int y = 8; y < h - 8; y++)
		for(int x = 8; x < w - 8; x++, n++)
			s += (double)(a[y * w + x] - b[y * w + x]) * (a[y * w + x] - b[y * w + x]);
	return s ? 10 * log10(255.0 * 255.0 * n / s) : 99;
}

static void plain(const uint8_t *in, int w, int h, uint8_t *out, int W, int H)
{
	for(int y = 0; y < H; y++)
		for(int x = 0; x < W; x++)
		{
			double px = (x + 0.5) * w / W - 0.5, py = (y + 0.5) * h / H - 0.5, s = 0;
			int bx = (int)floor(px), by = (int)floor(py);
			for(int j = -1; j < 3; j++)
				for(int i = -1; i < 3; i++)
				{
					double k = 1;
					for(int e = 0; e < 2; e++)
					{
						double t = fabs(e ? py - by - j : px - bx - i);
						k *= t < 1 ? 1 + t * t * (-2.5 + 1.5 * t) : t < 2 ? 2 + t * (-4 + t * (2.5 - 0.5 * t)) : 0;
					}
					int qx = bx + i < 0 ? 0 : bx + i >= w ? w - 1 : bx + i, qy = by + j < 0 ? 0 : by + j >= h ? h - 1 : by + j;
					s += in[qy * w + qx] * k;
				}
			out[y * W + x] = (uint8_t)(s < 0 ? 0 : s > 255 ? 255 : s + 0.5);
		}
}

static ID3D11Texture2D *texture(int w, int h, UINT bind, D3D11_USAGE usage, const void *data)
{
	D3D11_TEXTURE2D_DESC td = { .Width = (UINT)w, .Height = (UINT)h, .MipLevels = 1, .ArraySize = 1, .Format = DXGI_FORMAT_R8G8B8A8_UNORM, .SampleDesc = { 1, 0 },
		.Usage = usage, .BindFlags = bind, .CPUAccessFlags = usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0 };
	D3D11_SUBRESOURCE_DATA sd = { data, (UINT)w * 4, 0 };
	ID3D11Texture2D *t = NULL;
	if(FAILED(ID3D11Device_CreateTexture2D(dev, &td, data ? &sd : NULL, &t)))
		exit(printf("FAIL no textures\n"));
	return t;
}

static bool measure(Ai *ai, Fsr *fsr, const uint8_t *in, int w, int h, const uint8_t *real, int W, int H, const char *name, FILE *out)
{
	uint8_t *rgba = malloc((size_t)w * h * 4), *made = malloc((size_t)W * H);
	for(int i = 0; i < w * h; i++)
		memset(rgba + i * 4, in[i], 4);
	ID3D11Texture2D *small = texture(w, h, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, rgba), *read = texture(W, H, 0, D3D11_USAGE_STAGING, NULL);
	ID3D11Texture2D *big = texture(W, H, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, NULL);
	ID3D11ShaderResourceView *from = NULL;
	ID3D11UnorderedAccessView *to = NULL;
	ID3D11RenderTargetView *target = NULL;
	ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)small, NULL, &from);
	ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)big, NULL, &to);
	ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)big, NULL, &target);
	double score[3];
	plain(in, w, h, made, W, H);
	score[0] = psnr(made, real, W, H);
	for(int k = 1; k < 3; k++)
	{
		RECT whole = { 0, 0, W, H };
		bool ok = true;
		for(int i = 0; i < (k == 2 && !out ? 1 : k == 2 ? 40 : 1); i++)
			ok = ok && (k == 1 ? fsr_draw(fsr, from, w, h, target, whole, 0.4f, 0, NULL) : ai_enlarge(ai, from, w, h, to, W, H));
		if(!ok)
			return printf("FAIL %s\n", k == 1 ? fsr->error : ai->error), false;
		D3D11_MAPPED_SUBRESOURCE m;
		ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)read, (ID3D11Resource *)big);
		if(FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)read, 0, D3D11_MAP_READ, 0, &m)))
			return false;
		for(int y = 0; y < H; y++)
			for(int x = 0; x < W; x++)
				made[y * W + x] = ((uint8_t *)m.pData)[y * m.RowPitch + x * 4 + 1];
		ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)read, 0);
		score[k] = psnr(made, real, W, H);
	}
	if(out)
	{
		fwrite(made, 1, (size_t)W * H, out);
		ID3D11Query *q = ai->q_disjoint;
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d;
		while(ai->timing && ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q, &d, sizeof(d), 0) != S_OK)
			;
		ai_enlarge(ai, from, w, h, to, W, H);
	}
	bool good = score[2] > score[0] + 0.5;
	printf("%s %s: network %.2f dB, FSR %.2f, plain %.2f, %.2f ms on the card\n", good ? "ok  " : "FAIL", name, score[2], score[1], score[0], ai->gpu_ms);
	free(rgba);
	free(made);
	FG_RELEASE(from);
	FG_RELEASE(to);
	FG_RELEASE(target);
	FG_RELEASE(small);
	FG_RELEASE(big);
	FG_RELEASE(read);
	return good;
}

// The vivid picture leaves black, white and the dark alone, and puts no halo beside an edge
static bool vivid_safe(Fsr *fsr)
{
	enum { W = 640, H = 360 };
	static uint8_t p[W * H * 4];
	for(int i = 0; i < W * H; i++) // black, dark, grey, light and white, side by side
		memset(p + i * 4, (const uint8_t[]){ 0, 14, 90, 170, 255 }[i % W / 128], 4);
	ID3D11Texture2D *in = texture(W, H, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, p), *out = texture(W, H, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, NULL), *read = texture(W, H, 0, D3D11_USAGE_STAGING, NULL);
	ID3D11ShaderResourceView *from = NULL;
	ID3D11RenderTargetView *target = NULL;
	ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)in, NULL, &from);
	ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)out, NULL, &target);
	RECT whole = { 0, 0, W, H };
	D3D11_MAPPED_SUBRESOURCE m;
	bool ok = fsr_draw(fsr, from, W, H, target, whole, 0, 1, NULL) && fsr->small_w;
	ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)read, (ID3D11Resource *)out);
	if(!ok || FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)read, 0, D3D11_MAP_READ, 0, &m)))
		return printf("FAIL vivid picture: %s\n", fsr->error), false;
	const uint8_t *row = (const uint8_t *)m.pData + 180 * m.RowPitch;
	int flat[5], halo = 0;
	for(int k = 0; k < 5; k++)
	{
		flat[k] = row[(k * 128 + 64) * 4];
		for(int x = k * 128 + 2; x < k * 128 + 126; x++)
			halo = abs(row[x * 4] - flat[k]) > halo ? abs(row[x * 4] - flat[k]) : halo;
	}
	ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)read, 0);
	ok = flat[0] == 0 && flat[1] >= 13 && flat[1] <= 15 && flat[2] < flat[3] && flat[3] > 170 && flat[4] == 255 && halo <= 6;
	printf("%s vivid picture: 0 14 90 170 255 become %d %d %d %d %d, at most %d off beside an edge\n", ok ? "ok  " : "FAIL", flat[0], flat[1], flat[2], flat[3], flat[4], halo);
	FG_RELEASE(from);
	FG_RELEASE(target);
	FG_RELEASE(in);
	FG_RELEASE(out);
	FG_RELEASE(read);
	return ok;
}

// Circles, slanted bars and small blocks like writing, drawn at 6 times the size and brought down evenly
static uint8_t *drawn(int w, int h, int kind)
{
	uint8_t *p = malloc((size_t)w * h);
	for(int y = 0; y < h; y++)
		for(int x = 0; x < w; x++)
		{
			double s = 0;
			for(int j = 0; j < 6; j++)
				for(int i = 0; i < 6; i++)
				{
					double u = (x + (i + 0.5) / 6) / w * 480, v = (y + (j + 0.5) / 6) / h * 270;
					if(kind == 0)
						s += fmod(sqrt((u - 200) * (u - 200) + (v - 150) * (v - 150)), 24) < 9 ? 210 : 60;
					else if(kind == 1)
						s += fmod(u * 0.8 + v * 0.35 + 900, 17) < 6 ? 40 : fmod(v * 0.9 - u * 0.2 + 900, 31) < 5 ? 230 : 130;
					else
					{
						unsigned c = ((unsigned)(u / 2.5) * 73856093u) ^ ((unsigned)(v / 2.5) * 19349663u);
						s += ((unsigned)(u / 15) + (unsigned)(v / 20)) % 2 && (c >> 7) % 3 ? 235 : 35;
					}
				}
			p[y * w + x] = (uint8_t)(s / 36 + 0.5);
		}
	return p;
}

int main(int argc, char **argv)
{
	bool warp = argc > 1 && strcmp(argv[argc - 1], "warp") == 0;
	argc -= warp;
	if(FAILED(D3D11CreateDevice(NULL, warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx)))
		return printf("FAIL no graphics device\n"), 1;
	Ai ai;
	Fsr fsr;
	if(!ai_open(&ai, dev, ctx))
		return printf("FAIL %s\n", ai.error), 1;
	if(!fsr_open(&fsr, dev, ctx))
		return printf("FAIL %s\n", fsr.error), 1;
	int bad = 0;
	if(argc > 6)
	{
		int w = atoi(argv[1]), h = atoi(argv[2]), W = atoi(argv[4]), H = atoi(argv[5]);
		uint8_t *a = malloc((size_t)w * h), *b = malloc((size_t)W * H);
		FILE *f = fopen(argv[3], "rb"), *g = fopen(argv[6], "rb"), *out = argc > 7 ? fopen(argv[7], "wb") : NULL;
		if(!f || !g || fread(a, 1, (size_t)w * h, f) != (size_t)w * h || fread(b, 1, (size_t)W * H, g) != (size_t)W * H)
			return printf("FAIL can't read the pictures\n"), 1;
		bad = !measure(&ai, &fsr, a, w, h, b, W, H, argv[3], out);
		if(out)
			fclose(out);
	}
	else
	{
		bad += !vivid_safe(&fsr);
		for(int k = 0; k < 3; k++)
		{
			static const char *const names[] = { "rings", "slanted bars", "writing" };
			uint8_t *a = drawn(480, 270, k), *b = drawn(720, 405, k), *c = drawn(960, 540, k);
			char name[64];
			snprintf(name, sizeof(name), "%s, 1.5 times", names[k]);
			bad += !measure(&ai, &fsr, a, 480, 270, b, 720, 405, name, NULL);
			snprintf(name, sizeof(name), "%s, twice", names[k]);
			bad += !measure(&ai, &fsr, a, 480, 270, c, 960, 540, name, NULL);
			free(a);
			free(b);
			free(c);
		}
	}
	ai_close(&ai);
	fsr_close(&fsr);
	return bad != 0;
}
