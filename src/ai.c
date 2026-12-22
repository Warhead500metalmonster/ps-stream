// Enlarges the picture with a small neural network, on any graphics card with DirectX 11. It was trained for
// this app on pictures that were made smaller and compressed with H.265 as a stream is, to give back the
// originals: it draws edges sharp and leaves out much of what compression added. Six layers of 3x3, 16
// values wide, look at the brightness of the small picture and make one of twice its width and height, which
// is then fitted to the window. The colours follow that brightness: each pixel takes them from the small ones
// beside it that are about as bright, so the colour of the sky doesn't run over the edge of a mountain.
//
// The numbers it learned are in ai_weights.h, made by scripts/ai_train.c. Included after framegen.c.

#include "ai_weights.h" // AI_LAYERS, AI_WIDE, ai_scale[layer], ai_weights[]: per layer w[9][in][out], then b[out]

static const char ai_hlsl[] =
"#define SIDE 20\n" // how much brightness counts in choosing the colour
"cbuffer P : register(b0) { float2 src; float2 dst; };\n"
"cbuffer W : register(b1) { row_major float4x4 w[144]; float4 b[4]; };\n"
"Texture2D<float4> T : register(t0);\n"
"Texture2DArray<float4> L : register(t1);\n"
"Texture2D<float> Y : register(t2);\n"
"RWTexture2DArray<float4> O : register(u0);\n"
"RWTexture2D<float> OY : register(u1);\n"
"RWTexture2D<float4> OC : register(u2);\n"
"float lum(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }\n"
"float4 weigh(float f) { return float4(f * (-0.5 + f * (1 - 0.5 * f)), 1 + f * f * (-2.5 + 1.5 * f), f * (0.5 + f * (2 - 1.5 * f)), f * f * (-0.5 + 0.5 * f)); }\n"

"[numthreads(8,8,1)] void first(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)src)) return;\n"
"  int2 last = int2(src) - 1; float4 o[4] = { b[0], b[1], b[2], b[3] };\n"
"  [unroll] for(int t = 0; t < 9; t++) {\n"
"    float v = lum(T[clamp(int2(id.xy) + int2(t % 3 - 1, t / 3 - 1), 0, last)].rgb);\n"
"    [unroll] for(int k = 0; k < 4; k++) o[k] += v * w[t * 4 + k][0];\n"
"  }\n"
"  [unroll] for(int k = 0; k < 4; k++) O[uint3(id.xy, k)] = max(o[k], o[k] * 0.1);\n"
"}\n"

"[numthreads(8,8,1)] void middle(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)src)) return;\n"
"  int2 last = int2(src) - 1; float4 o[4] = { b[0], b[1], b[2], b[3] };\n"
"  [unroll] for(int t = 0; t < 9; t++) {\n"
"    int2 q = clamp(int2(id.xy) + int2(t % 3 - 1, t / 3 - 1), 0, last);\n"
"    [unroll] for(int i = 0; i < 4; i++) {\n"
"      float4 v = L[int3(q, i)];\n"
"      [unroll] for(int k = 0; k < 4; k++) o[k] += mul(v, w[(t * 4 + i) * 4 + k]);\n"
"    }\n"
"  }\n"
"  [unroll] for(int k = 0; k < 4; k++) O[uint3(id.xy, k)] = max(o[k], o[k] * 0.1);\n"
"}\n"

// What the network adds to a plain enlargement, for the four pixels each one becomes
"[numthreads(8,8,1)] void last(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)src)) return;\n"
"  int2 end = int2(src) - 1; float4 o = b[0];\n"
"  [unroll] for(int t = 0; t < 9; t++) {\n"
"    int2 q = clamp(int2(id.xy) + int2(t % 3 - 1, t / 3 - 1), 0, end);\n"
"    [unroll] for(int i = 0; i < 4; i++) o += mul(L[int3(q, i)], w[(t * 4 + i) * 4]);\n"
"  }\n"
"  OY[id.xy * 2] = o.x; OY[id.xy * 2 + uint2(1, 0)] = o.y; OY[id.xy * 2 + uint2(0, 1)] = o.z; OY[id.xy * 2 + 1] = o.w;\n"
"}\n"

"[numthreads(8,8,1)] void fitted(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)dst)) return;\n"
"  float2 at = (id.xy + 0.5) * src / dst - 0.5, by = (id.xy + 0.5) * 2 * src / dst - 0.5; int2 q = int2(floor(at)), r = int2(floor(by));\n"
"  float4 wx = weigh(at.x - q.x), wy = weigh(at.y - q.y), vx = weigh(by.x - r.x), vy = weigh(by.y - r.y); float3 c = 0, s[16]; float more = 0;\n"
"  [unroll] for(int y = 0; y < 4; y++) [unroll] for(int x = 0; x < 4; x++) {\n"
"    s[y * 4 + x] = T[clamp(q + int2(x, y) - 1, 0, int2(src) - 1)].rgb; c += s[y * 4 + x] * wx[x] * wy[y];\n"
"    more += Y[clamp(r + int2(x, y) - 1, 0, int2(src) * 2 - 1)] * vx[x] * vy[y];\n"
"  }\n"
"  float v = lum(c) + more, all = 0; float3 hue = 0;\n"
"  [unroll] for(int i = 0; i < 16; i++) {\n"
"    float2 o = float2(i % 4 - 1, i / 4 - 1) - (at - q); float l = lum(s[i]), k = exp(-dot(o, o) * 1.2 - abs(l - v) * SIDE) + 1e-6;\n"
"    hue += k * (s[i] - l); all += k;\n"
"  }\n"
"  OC[id.xy] = float4(saturate(v + hue / all), 1);\n"
"}\n";

enum { AI_FIRST, AI_MIDDLE, AI_LAST, AI_FITTED, AI_SHADERS };

typedef struct {
	ID3D11Device *dev;
	ID3D11DeviceContext *ctx;
	ID3D11ComputeShader *cs[AI_SHADERS];
	ID3D11Buffer *params, *weights[AI_LAYERS];
	ID3D11Texture2D *wide[2], *more;
	ID3D11ShaderResourceView *wide_in[2], *more_in;
	ID3D11UnorderedAccessView *wide_out[2], *more_out;
	int w, h;
	ID3D11Query *q_disjoint, *q_start, *q_end;
	bool timing;
	double gpu_ms; // running average, 0 until known
	int drawn;
	char error[160];
} Ai;

static void ai_textures_free(Ai *a)
{
	for(int i = 0; i < 2; i++)
	{
		FG_RELEASE(a->wide_in[i]);
		FG_RELEASE(a->wide_out[i]);
		FG_RELEASE(a->wide[i]);
	}
	FG_RELEASE(a->more_in);
	FG_RELEASE(a->more_out);
	FG_RELEASE(a->more);
	a->w = a->h = 0;
}

static void ai_close(Ai *a)
{
	ai_textures_free(a);
	for(int i = 0; i < AI_SHADERS; i++)
		FG_RELEASE(a->cs[i]);
	for(int i = 0; i < AI_LAYERS; i++)
		FG_RELEASE(a->weights[i]);
	FG_RELEASE(a->params);
	FG_RELEASE(a->q_disjoint);
	FG_RELEASE(a->q_start);
	FG_RELEASE(a->q_end);
}

static int ai_in(int l) { return l ? AI_WIDE : 1; }
static int ai_out(int l) { return l == AI_LAYERS - 1 ? 4 : AI_WIDE; }

// Compiling takes a moment, so it's done once, away from the thread that draws
static ID3DBlob *ai_code[AI_SHADERS];
static char ai_code_error[160];
static HANDLE ai_compiler;

static DWORD WINAPI ai_compile_main(void *arg)
{
	(void)arg;
	static const char *const entry[AI_SHADERS] = { "first", "middle", "last", "fitted" };
	for(int i = 0; i < AI_SHADERS; i++)
		if(!(ai_code[i] = gpu_compile(ai_hlsl, sizeof(ai_hlsl) - 1, entry[i], "cs_5_0", ai_code_error, sizeof(ai_code_error))))
			break;
	return 0;
}

static bool ai_ready(void)
{
	if(!ai_compiler)
		ai_compiler = CreateThread(NULL, 0, ai_compile_main, NULL, 0, NULL);
	return !ai_compiler || WaitForSingleObject(ai_compiler, 0) == WAIT_OBJECT_0;
}

static bool ai_open(Ai *a, ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
	memset(a, 0, sizeof(*a));
	a->dev = dev;
	a->ctx = ctx;
	if(ID3D11Device_GetFeatureLevel(dev) < D3D_FEATURE_LEVEL_11_0)
	{
		snprintf(a->error, sizeof(a->error), "the graphics card is older than DirectX 11");
		return false;
	}
	ai_ready();
	if(ai_compiler)
		WaitForSingleObject(ai_compiler, INFINITE);
	else
		ai_compile_main(NULL);
	bool ok = true;
	for(int i = 0; i < AI_SHADERS && ok; i++)
		ok = ai_code[i] && SUCCEEDED(ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(ai_code[i]), ID3D10Blob_GetBufferSize(ai_code[i]), NULL, &a->cs[i]));
	if(!ok)
		snprintf(a->error, sizeof(a->error), "%s", ai_code_error[0] ? ai_code_error : "the graphics card refused the shaders");
	D3D11_BUFFER_DESC pd = { .ByteWidth = 16, .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_CONSTANT_BUFFER };
	ok = ok && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &pd, NULL, &a->params));
	const short *from = ai_weights;
	for(int l = 0; l < AI_LAYERS && ok; l++)
	{
		// As the shaders want them: a 4x4 block for every four values in and four out
		static float to[144 * 16 + 16];
		memset(to, 0, sizeof(to));
		for(int t = 0; t < 9; t++)
			for(int i = 0; i < ai_in(l); i++)
				for(int o = 0; o < ai_out(l); o++, from++)
				{
					int block = l ? (t * 4 + i / 4) * 4 + o / 4 : t * 4 + o / 4;
					to[block * 16 + i % 4 * 4 + o % 4] = *from * ai_scale[l];
				}
		for(int o = 0; o < ai_out(l); o++, from++)
			to[144 * 16 + o] = *from * ai_scale[l];
		D3D11_BUFFER_DESC bd = { .ByteWidth = sizeof(to), .Usage = D3D11_USAGE_IMMUTABLE, .BindFlags = D3D11_BIND_CONSTANT_BUFFER };
		D3D11_SUBRESOURCE_DATA data = { to, 0, 0 };
		ok = SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, &data, &a->weights[l]));
	}
	D3D11_QUERY_DESC disjoint = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }, stamp = { D3D11_QUERY_TIMESTAMP, 0 };
	ok = ok && SUCCEEDED(ID3D11Device_CreateQuery(dev, &disjoint, &a->q_disjoint)) && SUCCEEDED(ID3D11Device_CreateQuery(dev, &stamp, &a->q_start))
		&& SUCCEEDED(ID3D11Device_CreateQuery(dev, &stamp, &a->q_end));
	if(!ok)
	{
		if(!a->error[0])
			snprintf(a->error, sizeof(a->error), "the graphics card can't hold the network");
		ai_close(a);
	}
	return ok;
}

static bool ai_textures(Ai *a, int w, int h)
{
	ai_textures_free(a);
	D3D11_TEXTURE2D_DESC td = { .Width = (UINT)w, .Height = (UINT)h, .MipLevels = 1, .ArraySize = 4, .Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
		.SampleDesc = { 1, 0 }, .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
	bool ok = true;
	for(int i = 0; i < 2 && ok; i++)
		ok = SUCCEEDED(ID3D11Device_CreateTexture2D(a->dev, &td, NULL, &a->wide[i]))
			&& SUCCEEDED(ID3D11Device_CreateShaderResourceView(a->dev, (ID3D11Resource *)a->wide[i], NULL, &a->wide_in[i]))
			&& SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(a->dev, (ID3D11Resource *)a->wide[i], NULL, &a->wide_out[i]));
	td.Width *= 2;
	td.Height *= 2;
	td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R16_FLOAT;
	ok = ok && SUCCEEDED(ID3D11Device_CreateTexture2D(a->dev, &td, NULL, &a->more))
		&& SUCCEEDED(ID3D11Device_CreateShaderResourceView(a->dev, (ID3D11Resource *)a->more, NULL, &a->more_in))
		&& SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(a->dev, (ID3D11Resource *)a->more, NULL, &a->more_out));
	if(!ok)
	{
		snprintf(a->error, sizeof(a->error), "the graphics card can't make the %dx%d textures", w, h);
		ai_textures_free(a);
		return false;
	}
	a->w = w;
	a->h = h;
	return true;
}

static void ai_run(Ai *a, int shader, int layer, ID3D11ShaderResourceView *t, ID3D11ShaderResourceView *l, ID3D11ShaderResourceView *y,
	ID3D11UnorderedAccessView *o, ID3D11UnorderedAccessView *oy, ID3D11UnorderedAccessView *oc, int w, int h)
{
	ID3D11ShaderResourceView *in[3] = { t, l, y }, *no_in[3] = { 0 };
	ID3D11UnorderedAccessView *out[3] = { o, oy, oc }, *no_out[3] = { 0 };
	ID3D11Buffer *numbers[2] = { a->params, a->weights[layer] };
	ID3D11DeviceContext_CSSetShader(a->ctx, a->cs[shader], NULL, 0);
	ID3D11DeviceContext_CSSetConstantBuffers(a->ctx, 0, 2, numbers);
	ID3D11DeviceContext_CSSetUnorderedAccessViews(a->ctx, 0, 3, out, NULL);
	ID3D11DeviceContext_CSSetShaderResources(a->ctx, 0, 3, in);
	ID3D11DeviceContext_Dispatch(a->ctx, (UINT)(w + 7) / 8, (UINT)(h + 7) / 8, 1);
	ID3D11DeviceContext_CSSetShaderResources(a->ctx, 0, 3, no_in);
	ID3D11DeviceContext_CSSetUnorderedAccessViews(a->ctx, 0, 3, no_out, NULL);
}

// Enlarges the RGB picture `in` of w x h into `out` of out_w x out_h. The caller holds the device's lock.
static bool ai_enlarge(Ai *a, ID3D11ShaderResourceView *in, int w, int h, ID3D11UnorderedAccessView *out, int out_w, int out_h)
{
	if((w != a->w || h != a->h) && !ai_textures(a, w, h))
		return false;
	if(a->timing)
	{
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d;
		UINT64 from, to;
		if(ID3D11DeviceContext_GetData(a->ctx, (ID3D11Asynchronous *)a->q_disjoint, &d, sizeof(d), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK
			&& ID3D11DeviceContext_GetData(a->ctx, (ID3D11Asynchronous *)a->q_start, &from, sizeof(from), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK
			&& ID3D11DeviceContext_GetData(a->ctx, (ID3D11Asynchronous *)a->q_end, &to, sizeof(to), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK)
		{
			a->timing = false;
			if(!d.Disjoint && d.Frequency && to >= from)
			{
				double ms = (double)(to - from) * 1000.0 / (double)d.Frequency;
				a->gpu_ms = a->gpu_ms > 0 ? a->gpu_ms * 0.9 + ms * 0.1 : ms;
			}
		}
	}
	bool time = !a->timing;
	if(time)
	{
		ID3D11DeviceContext_Begin(a->ctx, (ID3D11Asynchronous *)a->q_disjoint);
		ID3D11DeviceContext_End(a->ctx, (ID3D11Asynchronous *)a->q_start);
	}
	float p[4] = { (float)w, (float)h, (float)out_w, (float)out_h };
	ID3D11DeviceContext_UpdateSubresource(a->ctx, (ID3D11Resource *)a->params, 0, NULL, p, 0, 0);
	ai_run(a, AI_FIRST, 0, in, NULL, NULL, a->wide_out[0], NULL, NULL, w, h);
	for(int l = 1; l < AI_LAYERS - 1; l++)
		ai_run(a, AI_MIDDLE, l, NULL, a->wide_in[~l & 1], NULL, a->wide_out[l & 1], NULL, NULL, w, h);
	ai_run(a, AI_LAST, AI_LAYERS - 1, NULL, a->wide_in[AI_LAYERS & 1], NULL, NULL, a->more_out, NULL, w, h);
	ai_run(a, AI_FITTED, 0, in, NULL, a->more_in, NULL, NULL, out, out_w, out_h);
	if(time)
	{
		ID3D11DeviceContext_End(a->ctx, (ID3D11Asynchronous *)a->q_end);
		ID3D11DeviceContext_End(a->ctx, (ID3D11Asynchronous *)a->q_disjoint);
		a->timing = true;
	}
	a->drawn++;
	return true;
}
