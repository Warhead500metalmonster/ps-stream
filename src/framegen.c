// Frame generation: makes the picture halfway between two decoded ones on the graphics card, so a stream
// of 30 pictures a second is drawn as 60, or two or three pictures for 90 or 120. Nothing here touches the stream or the PS5.
//
// The motion is searched for from the middle: for each block of the new picture, the shift d is wanted
// for which the older picture at x - d and the newer one at x + d look alike. That gives every block of
// the new picture exactly one motion and leaves no holes to fill. The search starts on a picture 16 times
// smaller, where a fast turn is only a few pixels, and is refined on 8, 4 and 2 times smaller ones. Each
// pixel then picks the best of the motions around it, so edges don't take the motion of the block beside
// them, and things that stand still, like the score and the map, stay still.
//
// Included by main.c and by scripts/framegen_test.c, which measures it against pictures left out of a clip.

#include <d3d11.h>
#include <d3dcompiler.h>

#define FG_LEVELS 4 // 2, 4, 8 and 16 times smaller

static const char fg_hlsl[] =
"cbuffer P : register(b0) { float2 size; float2 grid; float scale; float coarse; float2 full; float time; float light; float2 none; };\n"
"#define PULL 0.015\n"
"SamplerState lin : register(s0);\n"
"Texture2D<float2> A : register(t0);\n"
"Texture2D<float2> B : register(t1);\n"
"Texture2D<float4> F : register(t2);\n" // motion found one level up, or the finished one
"Texture2D<float4> S : register(t3);\n"
"Texture2D<float2> AC : register(t4);\n"
"Texture2D<float2> BC : register(t5);\n"
"RWTexture2D<float> O1 : register(u0);\n"
"RWTexture2D<float2> O2 : register(u1);\n"
"RWTexture2D<float4> O4 : register(u2);\n"

"[numthreads(8,8,1)] void down(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)size)) return;\n"
"  O1[id.xy] = A.SampleLevel(lin, (id.xy + 0.5) / size, 0).x;\n"
"}\n"

// Brightness, and how a pixel stands out from what is around it. The second stays the same when a light
// comes on or a shadow passes, so motion can be followed through that.
"[numthreads(8,8,1)] void shape(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)size)) return;\n"
"  int2 last = int2(size) - 1; float m = 0;\n"
"  [unroll] for(int y = -2; y <= 2; y++) [unroll] for(int x = -2; x <= 2; x++) m += A[clamp(int2(id.xy) + int2(x, y), 0, last)].x;\n"
"  float v = A[id.xy].x; m /= 25;\n"
"  O2[id.xy] = float2(v, saturate(0.5 + 0.5 * (v - m) / (m + 0.1)));\n"
"}\n"
"float apart(float2 a, float2 b) { float2 d = abs(a - b); return d.x * 0.3 + d.y * 1.2; }\n"

// How badly the two pictures fit around c when moved by d, both in pixels of this level
"float fit(float2 c, float2 d) {\n"
"  float s = 0;\n"
"  [loop] for(int y = -4; y < 4; y++) [loop] for(int x = -4; x < 4; x++) {\n"
"    float2 p = c + float2(x, y) + 0.5;\n"
"    s += apart(A.SampleLevel(lin, (p - d) / size, 0), B.SampleLevel(lin, (p + d) / size, 0));\n"
"  }\n"
"  return s / 64;\n"
"}\n"

"[numthreads(4,4,1)] void search(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)grid)) return;\n"
"  float2 c = id.xy * 4 + 2;\n"
"  float2 best = 0; float e = fit(c, 0) * 0.95; float raw = e;\n"
"  float2 near = 0;\n"
"  if(coarse > 0) {\n"
"    [loop] for(int y = -4; y <= 4; y++) [loop] for(int x = -7; x <= 7; x++) {\n"
"      float2 d = float2(x, y); float r = fit(c, d) + 0.0012 * length(d);\n"
"      if(r < e) { e = r; best = d; }\n"
"    }\n"
"  } else {\n"
"    int2 up = int2(id.xy) / 2, last = int2(ceil(grid / 2)) - 1;\n"
"    int2 o[9] = { int2(0,0), int2(1,0), int2(-1,0), int2(0,1), int2(0,-1), int2(1,1), int2(-1,-1), int2(1,-1), int2(-1,1) };\n"
"    near = F[clamp(up, 0, last)].xy / scale;\n"
"    [loop] for(int i = 0; i < 9; i++) {\n"
"      float2 d = F[clamp(up + o[i], 0, last)].xy / scale; float r = fit(c, d) + (i ? 0.002 : 0);\n"
"      if(r < e) { e = r; best = d; }\n"
"    }\n"
"  }\n"
"  float2 old = S[id.xy].xy / scale; float ro = fit(c, old) + 0.001;\n"
"  if(ro < e) { e = ro; best = old; }\n"
"  [loop] for(float step = coarse > 0 ? 0.5 : 1; step > (light > 0 || scale > 2.5 ? 0.2 : 0.1); step *= 0.5) {\n"
"    float2 from = best;\n"
"    [loop] for(int y = -1; y <= 1; y++) [loop] for(int x = -1; x <= 1; x++) {\n"
"      if(x == 0 && y == 0) continue;\n"
"      float2 d = from + float2(x, y) * step; float r = fit(c, d) + (step < 0.2 ? 0.003 : 0.0008) * length(d - from) + 0.0005 * length(d - near);\n"
"      if(r < e) { e = r; best = d; }\n"
"    }\n"
"  }\n"
"  O4[id.xy] = float4(best * scale, e, 0);\n"
"}\n"

// Blocks agree with those around them: each takes the motion, its own or a neighbour's, that both fits the
// pictures and is close to the others. Those that show the same thing, being as bright, count
// more, and every other pass looks further away: a motion then travels along a lamp post or a fence without
// the wall behind it having a say. Run several times, so a good motion travels into blocks that found none.
"[numthreads(4,4,1)] void agree(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)grid)) return;\n"
"  float2 c = id.xy * 4 + 2; float3 v[9]; int n = 0;\n"
"  for(int y = -1; y <= 1; y++) for(int x = -1; x <= 1; x++) v[n++] = F[clamp(int2(id.xy) + int2(x, y) * (coarse > 1 ? 3 : 1), 0, int2(grid) - 1)].xyz;\n"
"  float2 best = 0; float least = 1e9, e = 0; float L[9];\n"
"  [loop] for(int k = 0; k < 9; k++) { float2 q = clamp(int2(id.xy) + int2(k % 3 - 1, k / 3 - 1), 0, int2(grid) - 1) * 4 + 2; float2 m = v[k].xy / scale; L[k] = A.SampleLevel(lin, (q - m) / size, 0).x; }\n"
"  [loop] for(int i = 0; i < 9; i++) {\n"
"    float own = A.SampleLevel(lin, (c - v[i].xy / scale) / size, 0).x;\n"
"    float sum = 0;\n"
"    for(int j = 0; j < 9; j++) sum += min(length(v[i].xy - v[j].xy) / scale, 8) * (0.15 + 0.85 * exp(-abs(own - L[j]) * 40));\n"
"    float f = i == 4 ? v[4].z : fit(c, v[i].xy / scale), r = f + sum * PULL;\n"
"    if(r < least) { least = r; best = v[i].xy; e = f; }\n"
"  }\n"
"  O4[id.xy] = float4(best, e, 0);\n"
"}\n"

// How well the whole picture fits: after a cut to another scene nothing does
"[numthreads(1,1,1)] void whole(uint3 id : SV_DispatchThreadID) {\n"
"  float sum = 0, bad = 0;\n"
"  [loop] for(uint y = 0; y < (uint)grid.y; y++) [loop] for(uint x = 0; x < (uint)grid.x; x++) { float e = F[uint2(x, y)].z; sum += e; bad += e > 0.06; }\n"
"  float n = grid.x * grid.y;\n"
"  O4[uint2(0, 0)] = float4(sum / n, bad / n, 0, 0);\n"
"}\n"

// The motion is half of the way between the two pictures. One made at another time than halfway is further
// from one of them and nearer to the other.
"float back() { return time * 2; }\n"
"float ahead() { return 2 - time * 2; }\n"

"float near_fit(float2 p, float2 d) {\n" // p and d in half-size pixels
"  float s = 0, all = 0;\n"
"  [loop] for(int i = 0; i < 21; i++) {\n"
"    int k = i + 1 + (i > 2) + (i > 17); float2 o = float2(k % 5 - 2, k / 5 - 2);\n" // 5x5 without its corners
"    float2 q = p + o; float w = 1 / (1.0 + 0.5 * dot(o, o));\n"
"    s += w * apart(A.SampleLevel(lin, (q - d * back()) / size, 0), B.SampleLevel(lin, (q + d * ahead()) / size, 0)); all += w;\n"
"  }\n"
"  return s / all;\n"
"}\n"

"[numthreads(8,8,1)] void pick(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)size)) return;\n"
"  float2 p = id.xy + 0.5;\n"
"  float2 at = p / 4 - 0.5; int2 b = int2(floor(at)); int2 last = int2(grid) - 1;\n"
"  float2 best = 0; float e = near_fit(p, 0) * 0.95;\n"
"  [loop] for(int y = -1; y <= 2; y++) [loop] for(int x = -1; x <= 2; x++) {\n"
"    float2 d = F[clamp(b + int2(x, y), 0, last)].xy / 2;\n"
"    float2 far = abs(at - (b + int2(x, y)));\n"
"    float r = near_fit(p, d) + 0.004 * max(far.x, far.y);\n"
"    if(r < e) { e = r; best = d; }\n"
"  }\n"
"  O4[id.xy] = float4(best * 2, max(e, 0), 0);\n"
"}\n"

// A pixel whose motion is unlike all those around it is a speck in the picture: it joins them, unless its
// own motion fits much better
"[numthreads(8,8,1)] void tidy(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)size)) return;\n"
"  float4 v[13]; int n = 0; int2 last = int2(size) - 1;\n"
"  for(int y = -2; y <= 2; y++) for(int x = -2; x <= 2; x++) if(abs(x) + abs(y) <= 2) v[n++] = F[clamp(int2(id.xy) + int2(x, y), 0, last)];\n"
"  float4 best = v[6]; float least = 1e9;\n"
"  [loop] for(int i = 0; i < 13; i++) {\n"
"    float sum = i == 6 ? -2 : 0;\n"
"    [loop] for(int j = 0; j < 13; j++) sum += min(length(v[i].xy - v[j].xy), 6) / (1 + v[j].z * 20);\n"
"    if(sum < least) { least = sum; best = v[i]; }\n"
"  }\n"
"  O4[id.xy] = best;\n"
"}\n"

// Neighbouring half-size pixels with nearly the same motion blend, others keep an edge between them
"float2 motion(float2 p, out float e) {\n"
"  float2 at = p / 2 - 0.5; int2 b = int2(floor(at)); float2 f = at - b; int2 last = int2(size) - 1;\n"
"  float4 m = F[clamp(int2(p / 2), 0, last)]; float2 sum = 0; float w = 0;\n"
"  [unroll] for(int y = 0; y <= 1; y++) [unroll] for(int x = 0; x <= 1; x++) {\n"
"    float4 v = F[clamp(b + int2(x, y), 0, last)];\n"
"    float k = (x ? f.x : 1 - f.x) * (y ? f.y : 1 - f.y) * (length(v.xy - m.xy) < 1.5) + 1e-4 * all(v.xy == m.xy);\n"
"    sum += v.xy * k; w += k;\n"
"  }\n"
"  e = m.z; return w > 0 ? sum / w : m.xy;\n"
"}\n"

// Where a moved point falls outside one picture, the other one alone has it
"float2 share(float2 a, float2 b) {\n"
"  float ia = all(a >= 0) && all(a <= 1), ib = all(b >= 0) && all(b <= 1);\n"
"  return ia == ib ? float2(1 - time, time) : float2(ia, ib);\n"
"}\n"

"bool cut() { float4 s = S[uint2(0, 0)]; return s.x > 0.05 && s.y > 0.4; }\n"

// Catmull-Rom: plain blending between pixels softens a moved picture, and every second one being softer
// shows as a flicker in fine detail
"float sharp(Texture2D<float2> t, float2 uv) {\n"
"  float2 at = uv * full - 0.5, b = floor(at), f = at - b;\n"
"  float2 w0 = f * (-0.5 + f * (1 - 0.5 * f)), w1 = 1 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w12 = w1 + w2;\n"
"  float2 p0 = (b - 0.5) / full, p12 = (b + 0.5 + w2 / w12) / full, p3 = (b + 2.5) / full;\n"
"  float c = t.SampleLevel(lin, p12, 0).x, l = t.SampleLevel(lin, float2(p0.x, p12.y), 0).x, r = t.SampleLevel(lin, float2(p3.x, p12.y), 0).x;\n"
"  float u = t.SampleLevel(lin, float2(p12.x, p0.y), 0).x, d = t.SampleLevel(lin, float2(p12.x, p3.y), 0).x;\n"
"  float wc = w12.x * w12.y, wl = w0.x * w12.y, wr = w3.x * w12.y, wu = w12.x * w0.y, wd = w12.x * w3.y;\n"
"  return saturate((c * wc + l * wl + r * wr + u * wu + d * wd) / (wc + wl + wr + wu + wd));\n"
"}\n"

// The score and other writing lies over a picture that moves: what is the same in both pictures, and stands
// out from what is beside it, stays where it is
"float still(int2 p) {\n"
"  int2 last = int2(full) - 1; float lo = 1, hi = 0, off = 0;\n"
"  [unroll] for(int y = -1; y <= 1; y++) [unroll] for(int x = -1; x <= 1; x++) {\n"
"    int2 q = clamp(p + int2(x, y), 0, last); float a = A[q].x, b = B[q].x;\n"
"    lo = min(lo, a); hi = max(hi, a); off += abs(a - b) * (x || y ? 1 : 3);\n"
"  }\n"
"  return saturate((hi - lo) * 4 - 0.3) * saturate(1.6 - off / 11 / max(0.02, (hi - lo) * 0.12));\n"
"}\n"

// What pixel p shows if it moves by d
"float moved(float2 p, float2 d) {\n"
"  float2 a = (p - d * back()) / full, b = (p + d * ahead()) / full, w = share(a, b);\n"
"  return sharp(A, a) * w.x + sharp(B, b) * w.y;\n"
"}\n"

"[numthreads(8,8,1)] void make_y(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)full)) return;\n"
"  float2 p = id.xy + 0.5; float e; float2 d = motion(p, e); float y = 0;\n"
// At full size an edge falls between the half-size pixels: each pixel looks at the motions beside it, and
// takes what they show, the more the better they fit it. Taking only the best one tore edges a little.
"  if(light <= 0) {\n"
"    int2 h = int2(id.xy) / 2, last = int2(size) - 1; float fits[5], least = 1e9, all = 0;\n"
"    float2 c[5] = { d, F[clamp(h + int2(1, 0), 0, last)].xy, F[clamp(h - int2(1, 0), 0, last)].xy, F[clamp(h + int2(0, 1), 0, last)].xy, F[clamp(h - int2(0, 1), 0, last)].xy };\n"
"    [loop] for(int i = 0; i < 5; i++) {\n"
"      float s = i ? 0.02 : 0;\n"
"      [loop] for(int v = -1; v <= 1; v++) [loop] for(int x = -1; x <= 1; x++) {\n"
"        float2 q = p + float2(x, v);\n"
"        s += abs(A.SampleLevel(lin, (q - c[i] * back()) / full, 0).x - B.SampleLevel(lin, (q + c[i] * ahead()) / full, 0).x) * (x || v ? 1 : 2);\n"
"      }\n"
"      fits[i] = s; least = min(least, s);\n"
"    }\n"
"    [loop] for(int m = 0; m < 5; m++) {\n"
"      float k = exp((least - fits[m]) * 1.5); if(k < 0.02) continue;\n"
"      y += k * moved(p, c[m]); all += k;\n"
"    }\n"
"    y /= all;\n"
"  } else y = moved(p, d);\n"
"  float a0 = A[id.xy].x, b0 = B[id.xy].x;\n"
"  O1[id.xy] = cut() ? a0 : lerp(y, (a0 + b0) * 0.5, still(id.xy));\n"
"}\n"

"[numthreads(8,8,1)] void make_uv(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)(full / 2))) return;\n"
"  float2 p = (id.xy + 0.5) * 2; float e; float2 d = motion(p, e); if(cut()) d = 0;\n"
"  float2 a = (p - d * back()) / full, b = (p + d * ahead()) / full, w = share(a, b);\n"
"  float2 ca = AC.SampleLevel(lin, a, 0), cb = BC.SampleLevel(lin, b, 0), a0 = AC[id.xy], b0 = BC[id.xy];\n"
"  int2 q = id.xy * 2; float s = max(max(still(q), still(q + 1)), max(still(q + int2(1, 0)), still(q + int2(0, 1))));\n"
"  O2[id.xy] = cut() ? a0 : lerp(ca * w.x + cb * w.y, (a0 + b0) * 0.5, s);\n"
"}\n";

enum { FG_DOWN, FG_SHAPE, FG_SEARCH, FG_AGREE, FG_WHOLE, FG_PICK, FG_TIDY, FG_MAKE_Y, FG_MAKE_UV, FG_SHADERS };
static const char *const fg_entry[FG_SHADERS] = { "down", "shape", "search", "agree", "whole", "pick", "tidy", "make_y", "make_uv" };

typedef struct {
	ID3D11Texture2D *tex;
	ID3D11ShaderResourceView *in, *in_uv;
	ID3D11UnorderedAccessView *out, *out_uv;
} FgTex;

typedef struct {
	FgTex nv12, small[FG_LEVELS], shape[FG_LEVELS];
} FgPicture;

typedef struct {
	float size[2], grid[2], scale, coarse, full[2], time, light, none[2];
} FgParams;

typedef struct {
	ID3D11Device *dev;
	ID3D11DeviceContext *ctx;
	ID3D11ComputeShader *cs[FG_SHADERS];
	ID3D11SamplerState *linear;
	ID3D11Buffer *params;
	FgPicture pic[2];
	FgTex field[FG_LEVELS][2], fit, picked, tidied, made; // field[l][1] keeps the motion of the pair before
	int w, h, cur, have; // pic[cur] is the newer picture, and `have` of them are filled
	// How long the card takes, read back a few pictures later so nothing waits for it
	ID3D11Query *q_disjoint, *q_start, *q_end;
	bool timing;
	double gpu_ms; // running average, 0 until known
	int made_n;
	bool searched; // the motion between the last two is known
	bool light; // for slower graphics cards: about half the work, a little less exact
	char error[160];
} FrameGen;

#define FG_RELEASE(p) do { if(p) IUnknown_Release((IUnknown *)(p)); (p) = NULL; } while(0)

static void fg_tex_free(FgTex *t)
{
	FG_RELEASE(t->in);
	FG_RELEASE(t->in_uv);
	FG_RELEASE(t->out);
	FG_RELEASE(t->out_uv);
	FG_RELEASE(t->tex);
}

static void fg_pictures_free(FrameGen *f)
{
	for(int i = 0; i < 2; i++)
	{
		fg_tex_free(&f->pic[i].nv12);
		for(int l = 0; l < FG_LEVELS; l++)
		{
			fg_tex_free(&f->pic[i].small[l]);
			fg_tex_free(&f->pic[i].shape[l]);
			fg_tex_free(&f->field[l][i]);
		}
	}
	fg_tex_free(&f->fit);
	fg_tex_free(&f->picked);
	fg_tex_free(&f->tidied);
	fg_tex_free(&f->made);
	f->w = f->h = f->have = 0;
}

static void framegen_close(FrameGen *f)
{
	fg_pictures_free(f);
	for(int i = 0; i < FG_SHADERS; i++)
		FG_RELEASE(f->cs[i]);
	FG_RELEASE(f->linear);
	FG_RELEASE(f->params);
	FG_RELEASE(f->q_disjoint);
	FG_RELEASE(f->q_start);
	FG_RELEASE(f->q_end);
	f->dev = NULL;
	f->ctx = NULL;
}

// Windows carries the shader compiler, so it's looked up when needed instead of being a DLL the app
// can't start without
static ID3DBlob *gpu_compile(const char *source, size_t size, const char *entry, const char *target, char *error, size_t error_size)
{
	static pD3DCompile compile;
	if(!compile)
	{
		HMODULE dll = LoadLibraryExW(L"d3dcompiler_47.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
		compile = dll ? (pD3DCompile)(void *)GetProcAddress(dll, "D3DCompile") : NULL;
	}
	if(!compile)
	{
		snprintf(error, error_size, "Windows has no shader compiler");
		return NULL;
	}
	ID3DBlob *code = NULL, *message = NULL;
	if(FAILED(compile(source, size, NULL, NULL, NULL, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &message)))
	{
		snprintf(error, error_size, "shader %s: %.120s", entry, message ? (const char *)ID3D10Blob_GetBufferPointer(message) : "?");
		FG_RELEASE(code);
	}
	FG_RELEASE(message);
	return code;
}

// Compiling takes about a second, so it's done once, away from the thread that draws and without the
// decoder's lock. framegen_open waits for it, so ask framegen_ready first.
static ID3DBlob *fg_code[FG_SHADERS];
static char fg_code_error[160];
static HANDLE fg_compiler;

static DWORD WINAPI fg_compile_main(void *arg)
{
	(void)arg;
	for(int i = 0; i < FG_SHADERS; i++)
		if(!(fg_code[i] = gpu_compile(fg_hlsl, sizeof(fg_hlsl) - 1, fg_entry[i], "cs_5_0", fg_code_error, sizeof(fg_code_error))))
			break;
	return 0;
}

static bool framegen_ready(void)
{
	if(!fg_compiler)
		fg_compiler = CreateThread(NULL, 0, fg_compile_main, NULL, 0, NULL);
	return !fg_compiler || WaitForSingleObject(fg_compiler, 0) == WAIT_OBJECT_0;
}

static bool framegen_open(FrameGen *f, ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
	memset(f, 0, sizeof(*f));
	f->dev = dev;
	f->ctx = ctx;
	if(ID3D11Device_GetFeatureLevel(dev) < D3D_FEATURE_LEVEL_11_0)
	{
		snprintf(f->error, sizeof(f->error), "the graphics card is older than DirectX 11");
		return false;
	}
	framegen_ready();
	if(fg_compiler)
		WaitForSingleObject(fg_compiler, INFINITE);
	else
		fg_compile_main(NULL);
	for(int i = 0; i < FG_SHADERS; i++)
	{
		ID3DBlob *code = fg_code[i];
		if(!code)
			snprintf(f->error, sizeof(f->error), "%s", fg_code_error);
		else if(FAILED(ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &f->cs[i])))
			snprintf(f->error, sizeof(f->error), "the graphics card refused shader %s", fg_entry[i]);
		if(!f->cs[i])
		{
			framegen_close(f);
			return false;
		}
	}
	D3D11_SAMPLER_DESC sd = { .Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT, .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP,
		.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP, .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP, .ComparisonFunc = D3D11_COMPARISON_NEVER, .MaxLOD = D3D11_FLOAT32_MAX };
	D3D11_BUFFER_DESC bd = { .ByteWidth = sizeof(FgParams), .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_CONSTANT_BUFFER };
	D3D11_QUERY_DESC disjoint = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }, stamp = { D3D11_QUERY_TIMESTAMP, 0 };
	if(FAILED(ID3D11Device_CreateSamplerState(dev, &sd, &f->linear)) || FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &f->params))
		|| FAILED(ID3D11Device_CreateQuery(dev, &disjoint, &f->q_disjoint)) || FAILED(ID3D11Device_CreateQuery(dev, &stamp, &f->q_start))
		|| FAILED(ID3D11Device_CreateQuery(dev, &stamp, &f->q_end)))
	{
		snprintf(f->error, sizeof(f->error), "no memory on the graphics card");
		framegen_close(f);
		return false;
	}
	return true;
}

static bool fg_view(FrameGen *f, FgTex *t, DXGI_FORMAT format, ID3D11ShaderResourceView **in, ID3D11UnorderedAccessView **out)
{
	D3D11_SHADER_RESOURCE_VIEW_DESC sd = { .Format = format, .ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D, .Texture2D = { 0, 1 } };
	D3D11_UNORDERED_ACCESS_VIEW_DESC ud = { .Format = format, .ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D };
	return SUCCEEDED(ID3D11Device_CreateShaderResourceView(f->dev, (ID3D11Resource *)t->tex, &sd, in))
		&& (!out || SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(f->dev, (ID3D11Resource *)t->tex, &ud, out)));
}

static bool fg_tex(FrameGen *f, FgTex *t, int w, int h, DXGI_FORMAT format, bool write)
{
	D3D11_TEXTURE2D_DESC td = { .Width = (UINT)w, .Height = (UINT)h, .MipLevels = 1, .ArraySize = 1, .Format = format, .SampleDesc = { 1, 0 },
		.Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_SHADER_RESOURCE | (write ? D3D11_BIND_UNORDERED_ACCESS : 0) };
	if(FAILED(ID3D11Device_CreateTexture2D(f->dev, &td, NULL, &t->tex)))
		return false;
	if(format != DXGI_FORMAT_NV12)
		return fg_view(f, t, format, &t->in, write ? &t->out : NULL);
	return fg_view(f, t, DXGI_FORMAT_R8_UNORM, &t->in, write ? &t->out : NULL)
		&& fg_view(f, t, DXGI_FORMAT_R8G8_UNORM, &t->in_uv, write ? &t->out_uv : NULL);
}

static int fg_level_w(const FrameGen *f, int l) { return (f->w >> (l + 1)) > 8 ? f->w >> (l + 1) : 8; }
static int fg_level_h(const FrameGen *f, int l) { return (f->h >> (l + 1)) > 8 ? f->h >> (l + 1) : 8; }
static int fg_grid(int pixels) { return (pixels + 3) / 4; }

static bool fg_pictures(FrameGen *f, int w, int h)
{
	fg_pictures_free(f);
	f->w = w;
	f->h = h;
	bool ok = fg_tex(f, &f->fit, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, true) && fg_tex(f, &f->made, w, h, DXGI_FORMAT_NV12, true)
		&& fg_tex(f, &f->picked, fg_level_w(f, 0), fg_level_h(f, 0), DXGI_FORMAT_R16G16B16A16_FLOAT, true)
		&& fg_tex(f, &f->tidied, fg_level_w(f, 0), fg_level_h(f, 0), DXGI_FORMAT_R16G16B16A16_FLOAT, true);
	for(int i = 0; i < 2 && ok; i++)
	{
		ok = fg_tex(f, &f->pic[i].nv12, w, h, DXGI_FORMAT_NV12, false);
		for(int l = 0; l < FG_LEVELS && ok; l++)
			ok = fg_tex(f, &f->pic[i].small[l], fg_level_w(f, l), fg_level_h(f, l), DXGI_FORMAT_R8_UNORM, true)
				&& fg_tex(f, &f->pic[i].shape[l], fg_level_w(f, l), fg_level_h(f, l), DXGI_FORMAT_R8G8_UNORM, true)
				&& fg_tex(f, &f->field[l][i], fg_grid(fg_level_w(f, l)), fg_grid(fg_level_h(f, l)), DXGI_FORMAT_R16G16B16A16_FLOAT, true);
	}
	if(!ok)
	{
		snprintf(f->error, sizeof(f->error), "the graphics card can't make the %dx%d textures", w, h);
		fg_pictures_free(f);
	}
	return ok;
}

static void fg_run(FrameGen *f, int shader, const FgParams *p, ID3D11ShaderResourceView *const in[6], ID3D11UnorderedAccessView *o1,
	ID3D11UnorderedAccessView *o2, ID3D11UnorderedAccessView *o4, int w, int h, int group)
{
	ID3D11UnorderedAccessView *out[3] = { o1, o2, o4 }, *no_out[3] = { 0 };
	ID3D11ShaderResourceView *no_in[6] = { 0 };
	ID3D11DeviceContext_UpdateSubresource(f->ctx, (ID3D11Resource *)f->params, 0, NULL, p, 0, 0);
	ID3D11DeviceContext_CSSetShader(f->ctx, f->cs[shader], NULL, 0);
	ID3D11DeviceContext_CSSetConstantBuffers(f->ctx, 0, 1, &f->params);
	ID3D11DeviceContext_CSSetSamplers(f->ctx, 0, 1, &f->linear);
	ID3D11DeviceContext_CSSetUnorderedAccessViews(f->ctx, 0, 3, out, NULL);
	ID3D11DeviceContext_CSSetShaderResources(f->ctx, 0, 6, in);
	ID3D11DeviceContext_Dispatch(f->ctx, (UINT)((w + group - 1) / group), (UINT)((h + group - 1) / group), 1);
	ID3D11DeviceContext_CSSetShaderResources(f->ctx, 0, 6, no_in);
	ID3D11DeviceContext_CSSetUnorderedAccessViews(f->ctx, 0, 3, no_out, NULL);
}

// Takes in the next decoded picture. The caller holds the device's lock, here and below.
static bool framegen_push(FrameGen *f, ID3D11Texture2D *tex, UINT slice, int w, int h)
{
	w &= ~1;
	h &= ~1;
	if(w < 64 || h < 64)
		return false;
	if((w != f->w || h != f->h) && !fg_pictures(f, w, h))
		return false;
	f->cur ^= 1;
	f->searched = false;
	FgPicture *p = &f->pic[f->cur];
	D3D11_TEXTURE2D_DESC td;
	ID3D11Texture2D_GetDesc(tex, &td);
	if(td.Format != DXGI_FORMAT_NV12)
	{
		snprintf(f->error, sizeof(f->error), "the picture isn't in the NV12 format");
		return false;
	}
	D3D11_BOX box = { 0, 0, 0, (UINT)w, (UINT)h, 1 };
	ID3D11DeviceContext_CopySubresourceRegion(f->ctx, (ID3D11Resource *)p->nv12.tex, 0, 0, 0, 0, (ID3D11Resource *)tex, slice * td.MipLevels, &box);
	for(int l = 0; l < FG_LEVELS; l++)
	{
		int lw = fg_level_w(f, l), lh = fg_level_h(f, l);
		FgParams k = { .size = { (float)lw, (float)lh } };
		ID3D11ShaderResourceView *in[6] = { l ? p->small[l - 1].in : p->nv12.in };
		fg_run(f, FG_DOWN, &k, in, p->small[l].out, NULL, NULL, lw, lh, 8);
		ID3D11ShaderResourceView *small[6] = { p->small[l].in };
		fg_run(f, FG_SHAPE, &k, small, NULL, p->shape[l].out, NULL, lw, lh, 8);
	}
	if(f->have < 2)
		f->have++;
	return true;
}

// The pictures so far have nothing to do with the next one, as after a pause
static void framegen_forget(FrameGen *f)
{
	f->have = 0;
}

static void fg_read_time(FrameGen *f)
{
	D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d;
	UINT64 a, b;
	if(!f->timing || ID3D11DeviceContext_GetData(f->ctx, (ID3D11Asynchronous *)f->q_disjoint, &d, sizeof(d), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
		|| ID3D11DeviceContext_GetData(f->ctx, (ID3D11Asynchronous *)f->q_start, &a, sizeof(a), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
		|| ID3D11DeviceContext_GetData(f->ctx, (ID3D11Asynchronous *)f->q_end, &b, sizeof(b), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
		return;
	f->timing = false;
	if(d.Disjoint || !d.Frequency || b < a)
		return;
	double ms = (double)(b - a) * 1000.0 / (double)d.Frequency;
	f->gpu_ms = f->gpu_ms > 0 ? f->gpu_ms * 0.9 + ms * 0.1 : ms;
}

// The picture at `time` between the last two, 0 to 1, or NULL if there aren't two. Valid until the next call.
static ID3D11Texture2D *framegen_make(FrameGen *f, float time_at)
{
	if(f->have < 2)
		return NULL;
	fg_read_time(f);
	bool time = !f->timing && !f->searched; // the first of each pair, which has the search in it
	if(time)
	{
		ID3D11DeviceContext_Begin(f->ctx, (ID3D11Asynchronous *)f->q_disjoint);
		ID3D11DeviceContext_End(f->ctx, (ID3D11Asynchronous *)f->q_start);
	}
	FgPicture *a = &f->pic[f->cur ^ 1], *b = &f->pic[f->cur];
	for(int l = FG_LEVELS - 1; l >= 0 && !f->searched; l--)
	{
		int lw = fg_level_w(f, l), lh = fg_level_h(f, l), gw = fg_grid(lw), gh = fg_grid(lh);
		bool top = l == FG_LEVELS - 1;
		FgParams k = { { (float)lw, (float)lh }, { (float)gw, (float)gh }, (float)(2 << l), top, { (float)f->w, (float)f->h }, 0.5f, f->light };
		// field[l][1] still holds the last pair's motion here, which is a good first guess for this one's
		ID3D11ShaderResourceView *in[6] = { a->shape[l].in, b->shape[l].in, top ? NULL : f->field[l + 1][1].in, f->field[l][1].in };
		fg_run(f, FG_SEARCH, &k, in, NULL, NULL, f->field[l][0].out, gw, gh, 4);
		ID3D11ShaderResourceView *raw[6] = { NULL, NULL, f->field[l][0].in };
		if(l == 1)
			fg_run(f, FG_WHOLE, &k, raw, NULL, NULL, f->fit.out, 1, 1, 1);
		for(int pass = 0; pass < (f->light ? 1 : 5); pass++)
		{
			ID3D11ShaderResourceView *from[6] = { a->shape[l].in, b->shape[l].in, f->field[l][pass & 1].in };
			k.coarse = pass == 1 || pass == 3 ? 2 : 0;
			fg_run(f, FG_AGREE, &k, from, NULL, NULL, f->field[l][~pass & 1].out, gw, gh, 4);
		}
	}
	f->searched = true;
	int hw = fg_level_w(f, 0), hh = fg_level_h(f, 0);
	FgParams k = { { (float)hw, (float)hh }, { (float)fg_grid(hw), (float)fg_grid(hh) }, 2, 0, { (float)f->w, (float)f->h }, time_at, f->light };
	ID3D11ShaderResourceView *in[6] = { a->shape[0].in, b->shape[0].in, f->field[0][1].in };
	fg_run(f, FG_PICK, &k, in, NULL, NULL, f->picked.out, hw, hh, 8);
	ID3D11ShaderResourceView *rough[6] = { NULL, NULL, f->picked.in };
	fg_run(f, FG_TIDY, &k, rough, NULL, NULL, f->tidied.out, hw, hh, 8);
	ID3D11ShaderResourceView *y[6] = { a->nv12.in, b->nv12.in, f->tidied.in, f->fit.in };
	fg_run(f, FG_MAKE_Y, &k, y, f->made.out, NULL, NULL, f->w, f->h, 8);
	ID3D11ShaderResourceView *uv[6] = { a->nv12.in, b->nv12.in, f->tidied.in, f->fit.in, a->nv12.in_uv, b->nv12.in_uv };
	fg_run(f, FG_MAKE_UV, &k, uv, NULL, f->made.out_uv, NULL, f->w / 2, f->h / 2, 8);
	if(time)
	{
		ID3D11DeviceContext_End(f->ctx, (ID3D11Asynchronous *)f->q_end);
		ID3D11DeviceContext_End(f->ctx, (ID3D11Asynchronous *)f->q_disjoint);
		f->timing = true;
	}
	f->made_n++;
	return f->made.tex;
}
