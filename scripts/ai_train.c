// Trains the network of src/ai.c, on the processor. Not part of the build: run it to make new numbers.
// 1. Make pairs of grey pictures: NAME.hi, and NAME.lo at half its width and height, compressed as a stream is:
//      ffmpeg -i picture.png -vf format=gray -f rawvideo NAME.hi
//      ffmpeg -i picture.png -vf scale=iw/2:ih/2:flags=bicubic,format=yuv420p -c:v libx265 -x265-params crf=20 -frames:v 1 NAME.hevc
//      ffmpeg -i NAME.hevc -vf format=gray -f rawvideo NAME.lo
// 2. List them as "NAME width height" of the small one, those to measure on last.
// 3. gcc -O3 -march=native -ffast-math -fopenmp -Wno-psabi ai_train.c -o ai_train
//    ai_train LIST HOW_MANY_TO_LEARN_FROM SECONDS THREADS net.bin
// 4. python ai_pack.py net.bin ../src/ai_weights.h
//
// The numbers in use come from 59 pictures: the ones that come with Windows, at three sizes, and this app's
// own window. 9 minutes on 12 threads.
#include <stdbool.h>
#include <math.h>
#include <omp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define C 16
typedef float V __attribute__((vector_size(32)));
#ifndef LAYERS
#define LAYERS 6 // with the first and last
#endif
#define P 32 // the part of a patch that counts, in small pixels
#define IN (P + 2 * LAYERS)
typedef struct { int w, h; uint8_t *lo, *hi; } Img; // hi is 2w x 2h
static Img img[400]; static int nimg;
static int in_of(int l) { return l ? C : 1; }
static int out_of(int l) { return l == LAYERS - 1 ? 4 : C; }
typedef struct { float w[LAYERS][9][C][C], b[LAYERS][C] __attribute__((aligned(32))); } __attribute__((aligned(32))) Net; // w[layer][tap][in][out]
static Net net, m1, m2, best;
typedef struct { float a[LAYERS + 1][IN * IN][C] __attribute__((aligned(32))), g[LAYERS + 1][IN * IN][C]; Net grad; double loss, base; } Work;
static uint32_t rnd(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }
static float cr(int k, float f) { return k == 0 ? f * (-0.5f + f * (1 - 0.5f * f)) : k == 1 ? 1 + f * f * (-2.5f + 1.5f * f) : k == 2 ? f * (0.5f + f * (2 - 1.5f * f)) : f * f * (-0.5f + 0.5f * f); }
static float base_at(const float *lo, int stride, int x, int y, int sx, int sy) // the big pixel (sx,sy) of small pixel (x,y)
{
	float fx = sx ? 0.25f : 0.75f, fy = sy ? 0.25f : 0.75f, s = 0; int x0 = x - (sx ? 1 : 2), y0 = y - (sy ? 1 : 2);
	for(int j = 0; j < 4; j++) for(int i = 0; i < 4; i++) s += lo[((y0 + j) * stride + x0 + i) * C] * cr(i, fx) * cr(j, fy);
	return s;
}
static void forward(const Net *n, Work *k)
{
	for(int l = 0; l < LAYERS; l++)
	{
		int from = l + 1, to = IN - l - 1, ni = in_of(l);
		for(int y = from; y < to; y++) for(int x = from; x < to; x++)
		{
			V o0 = *(const V *)n->b[l], o1 = *(const V *)(n->b[l] + 8);
			for(int t = 0; t < 9; t++)
			{
				const float *a = k->a[l][(y + t / 3 - 1) * IN + x + t % 3 - 1];
				for(int i = 0; i < ni; i++) { V v = a[i] - (V){0}; const V *w = (const V *)n->w[l][t][i]; o0 += v * w[0]; o1 += v * w[1]; }
			}
			float o[C] __attribute__((aligned(32))); *(V *)o = o0; *(V *)(o + 8) = o1;
			float *d = k->a[l + 1][y * IN + x];
			if(l < LAYERS - 1) for(int c = 0; c < C; c++) d[c] = o[c] > 0 ? o[c] : o[c] * 0.1f; else memcpy(d, o, sizeof(o));
		}
	}
}
static void patch(const Net *n, Work *k, uint32_t *s, bool learn, int first, int last)
{
	Img *im; int x0, y0; uint32_t turn = rnd(s);
	double var;
	for(int tries = 0;; tries++)
	{
		im = &img[first + rnd(s) % (last - first)]; x0 = rnd(s) % (im->w - IN); y0 = rnd(s) % (im->h - IN);
		double a = 0, b = 0; for(int y = 8; y < IN - 8; y += 3) for(int x = 8; x < IN - 8; x += 3) { double v = im->lo[(y0 + y) * im->w + x0 + x]; a += v; b += v * v; }
		int q = 0; for(int y = 8; y < IN - 8; y += 3) for(int x = 8; x < IN - 8; x += 3) q++;
		var = b / q - a / q * a / q; if(var > 60 || tries > 6) break; // flat sky teaches little
	}
	#define AT(p, st, x, y, n_) (p)[(((turn & 4) ? ((turn & 1) ? (n_) - 1 - (x) : (x)) : ((turn & 2) ? (n_) - 1 - (y) : (y)))) * (st) + ((turn & 4) ? ((turn & 2) ? (n_) - 1 - (y) : (y)) : ((turn & 1) ? (n_) - 1 - (x) : (x)))]
	const uint8_t *lo = im->lo + y0 * im->w + x0, *hi = im->hi + (size_t)y0 * 2 * im->w * 2 + x0 * 2;
	static float lum[1]; (void)lum;
	for(int y = 0; y < IN; y++) for(int x = 0; x < IN; x++) k->a[0][y * IN + x][0] = AT(lo, im->w, x, y, IN) / 255.0f;
	forward(n, k);
	memset(k->g[LAYERS], 0, sizeof(k->g[LAYERS]));
	for(int y = LAYERS; y < IN - LAYERS; y++) for(int x = LAYERS; x < IN - LAYERS; x++) for(int q = 0; q < 4; q++)
	{
		float b = base_at(&k->a[0][0][0], IN, x, y, q & 1, q >> 1), t = AT(hi, im->w * 2, x * 2 + (q & 1), y * 2 + (q >> 1), IN * 2) / 255.0f, e = b + k->a[LAYERS][y * IN + x][q] - t;
		k->loss += e * e; k->base += (b - t) * (b - t);
		k->g[LAYERS][y * IN + x][q] = e / sqrtf(e * e + 1e-4f);
	}
	if(!learn) return;
	for(int l = LAYERS - 1; l >= 0; l--)
	{
		int from = LAYERS > l ? l + 1 : 0, to = IN - l - 1, ni = in_of(l), lo_ = LAYERS, hi_ = IN - LAYERS;
		int rf = lo_ - (LAYERS - 1 - l), rt = hi_ + (LAYERS - 1 - l); if(rf < from) rf = from; if(rt > to) rt = to;
		memset(k->g[l], 0, sizeof(k->g[l]));
		for(int y = rf; y < rt; y++) for(int x = rf; x < rt; x++)
		{
			float d[C] __attribute__((aligned(32))); memcpy(d, k->g[l + 1][y * IN + x], sizeof(d));
			if(l < LAYERS - 1) { const float *o = k->a[l + 1][y * IN + x]; for(int c = 0; c < C; c++) d[c] = o[c] > 0 ? d[c] : d[c] * 0.1f; }
			for(int c = 0; c < C; c++) k->grad.b[l][c] += d[c];
			V d0 = *(V *)d, d1 = *(V *)(d + 8);
			for(int t = 0; t < 9; t++)
			{
				int at = (y + t / 3 - 1) * IN + x + t % 3 - 1; const float *a = k->a[l][at]; float *g = k->g[l][at];
				for(int i = 0; i < ni; i++)
				{
					V v = a[i] - (V){0}, *gw = (V *)k->grad.w[l][t][i]; const V *w = (const V *)n->w[l][t][i];
					gw[0] += v * d0; gw[1] += v * d1;
					V m = w[0] * d0 + w[1] * d1; g[i] += m[0] + m[1] + m[2] + m[3] + m[4] + m[5] + m[6] + m[7];
				}
			}
		}
	}
}
static double test(int first, int last, double *base, Work **wk, int nt)
{
	double loss = 0, b = 0; int n = 960;
	#pragma omp parallel for num_threads(nt) reduction(+:loss,b) schedule(static)
	for(int i = 0; i < n; i++) { Work *k = wk[omp_get_thread_num()]; uint32_t s = 7777 + i * 7919; for(int j = 0; j < 5; j++) rnd(&s); k->loss = k->base = 0; patch(&net, k, &s, false, first, last); loss += k->loss; b += k->base; }
	*base = 10 * log10(n * P * P * 4 / b); return 10 * log10(n * P * P * 4 / loss);
}
int main(int argc, char **argv) // train <list> <held out from> <seconds> <threads> <out> [start from]
{
	FILE *f = fopen(argv[1], "r"); char name[256]; int w, h;
	while(fscanf(f, "%255s %d %d", name, &w, &h) == 3)
	{
		Img *i = &img[nimg++]; i->w = w; i->h = h; i->lo = malloc(w * h); i->hi = malloc(w * h * 4); char p[300];
		snprintf(p, 300, "%s.lo", name); FILE *a = fopen(p, "rb"); snprintf(p, 300, "%s.hi", name); FILE *b = fopen(p, "rb");
		if(!a || !b || fread(i->lo, 1, w * h, a) != (size_t)w * h || fread(i->hi, 1, w * h * 4, b) != (size_t)w * h * 4) return printf("bad %s\n", name), 1;
		fclose(a); fclose(b);
	}
	int held = atoi(argv[2]), nt = atoi(argv[4]); double seconds = atof(argv[3]);
	uint32_t s = 12345;
	for(int l = 0; l < LAYERS; l++) for(int t = 0; t < 9; t++) for(int i = 0; i < in_of(l); i++) for(int o = 0; o < out_of(l); o++)
		net.w[l][t][i][o] = ((rnd(&s) & 0xffff) / 32768.0f - 1) * sqrtf(3.0f / (9 * in_of(l))) * (l == LAYERS - 1 ? 0.05f : 1);
	if(argc > 6) { FILE *g = fopen(argv[6], "rb"); if(!g || fread(&net, sizeof(net), 1, g) != 1) return 2; fclose(g); }
	Work **wk = malloc(sizeof(*wk) * nt); for(int i = 0; i < nt; i++) wk[i] = _aligned_malloc(sizeof(Work), 64);
	int batch = nt * 2; double t0 = omp_get_wtime(), top = 0, said = 0;
	for(int step = 1;; step++)
	{
		double done = (omp_get_wtime() - t0) / seconds; if(done >= 1) done = 1;
		float lr = 0.0015f * (float)(0.5 * (1 + cos(3.14159265 * done))) + 1e-5f; if(step < 300) lr *= step / 300.0f;
		#pragma omp parallel num_threads(nt)
		{
			int me = omp_get_thread_num(); Work *k = wk[me]; memset(&k->grad, 0, sizeof(Net));
			uint32_t q = step * 2654435761u + me * 40503u + 1; for(int j = 0; j < 4; j++) rnd(&q);
			for(int j = 0; j < batch / nt; j++) patch(&net, k, &q, true, 0, held);
		}
		float *W = (float *)&net, *A = (float *)&m1, *B = (float *)&m2; size_t n = sizeof(Net) / 4; float scale = 1.0f / (batch * P * P * 4);
		float c1 = 1 - powf(0.9f, step), c2 = 1 - powf(0.999f, step);
		#pragma omp parallel for num_threads(nt) schedule(static)
		for(size_t i = 0; i < n; i++)
		{
			float g = 0; for(int t = 0; t < nt; t++) g += ((float *)&wk[t]->grad)[i]; g *= scale;
			if(g == 0) continue;
			A[i] = 0.9f * A[i] + 0.1f * g; B[i] = 0.999f * B[i] + 0.001f * g * g; W[i] -= lr * (A[i] / c1) / (sqrtf(B[i] / c2) + 1e-8f);
		}
		if(omp_get_wtime() - said > seconds / 12 || done >= 1)
		{
			double base, d = test(held, nimg, &base, wk, nt); said = omp_get_wtime();
			if(d > top) { top = d; best = net; FILE *o = fopen(argv[5], "wb"); fwrite(&best, sizeof(best), 1, o); fclose(o); }
			printf("%.0f s, step %d: held out %.3f dB, plain %.3f\n", omp_get_wtime() - t0, step, d, base); fflush(stdout);
		}
		if(done >= 1) break;
	}
	return 0;
}
