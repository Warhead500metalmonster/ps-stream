// Enlarges the picture with AMD FidelityFX Super Resolution 1.0, for graphics cards without NVIDIA's RTX
// Video Super Resolution. EASU finds the direction of each edge and stretches along it instead of across,
// and RCAS sharpens the result as far as it can without ringing. Written for this app after AMD's
// ffx_fsr1.h, which is under the MIT license:
//
// Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
// associated documentation files (the "Software"), to deal in the Software without restriction, including
// without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the
// following conditions: The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
// KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
// PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR
// ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//
// Uses the shader compiler of framegen.c and the network of ai.c, so it's included after them.

static const char fsr_hlsl[] =
"cbuffer P : register(b0) { float2 src; float2 dst; float2 at; float sharp; float pad; };\n"
"Texture2D<float4> T : register(t0);\n"
"RWTexture2D<float4> O : register(u0);\n"
"float3 px(int2 p) { return T[clamp(p, 0, int2(src) - 1)].rgb; }\n"
"float lum(float3 c) { return c.b * 0.5 + c.r * 0.5 + c.g; }\n"

"void edge(inout float2 dir, inout float len, float w, float a, float b, float c, float d, float e) {\n"
"  float dx = d - b, lx = saturate(abs(dx) / max(max(abs(d - c), abs(c - b)), 1e-5));\n"
"  float dy = e - a, ly = saturate(abs(dy) / max(max(abs(e - c), abs(c - a)), 1e-5));\n"
"  dir += float2(dx, dy) * w; len += (lx * lx + ly * ly) * w;\n"
"}\n"

"void tap(inout float3 sum, inout float all, float2 off, float2 dir, float2 len, float lob, float clp, float3 c) {\n"
"  float2 v = float2(dot(off, dir), dot(off, float2(-dir.y, dir.x))) * len;\n"
"  float d = min(dot(v, v), clp), wb = 0.4 * d - 1, wa = lob * d - 1;\n"
"  wb *= wb; wa *= wa; float w = (1.5625 * wb - 0.5625) * wa;\n"
"  sum += c * w; all += w;\n"
"}\n"

"[numthreads(8,8,1)] void easu(uint3 id : SV_DispatchThreadID) {\n"
"  if(any(id.xy >= (uint2)dst)) return;\n"
"  float2 p = (id.xy + 0.5) * src / dst - 0.5; int2 q = int2(floor(p)); p -= q;\n"
"  float3 b = px(q + int2(0,-1)), c = px(q + int2(1,-1)), e = px(q + int2(-1,0)), f = px(q), g = px(q + int2(1,0)), h = px(q + int2(2,0));\n"
"  float3 i = px(q + int2(-1,1)), j = px(q + int2(0,1)), k = px(q + int2(1,1)), l = px(q + int2(2,1)), n = px(q + int2(0,2)), o = px(q + int2(1,2));\n"
"  float bl = lum(b), cl = lum(c), el = lum(e), fl = lum(f), gl = lum(g), hl = lum(h), il = lum(i), jl = lum(j), kl = lum(k), ll = lum(l), nl = lum(n), ol = lum(o);\n"
"  float2 dir = 0; float len = 0;\n"
"  edge(dir, len, (1 - p.x) * (1 - p.y), bl, el, fl, gl, jl);\n"
"  edge(dir, len, p.x * (1 - p.y), cl, fl, gl, hl, kl);\n"
"  edge(dir, len, (1 - p.x) * p.y, fl, il, jl, kl, nl);\n"
"  edge(dir, len, p.x * p.y, gl, jl, kl, ll, ol);\n"
"  float r = dot(dir, dir); dir = r < 1.0 / 32768 ? float2(1, 0) : dir * rsqrt(r);\n"
"  len *= 0.5; len *= len;\n"
"  float stretch = 1 / max(abs(dir.x), abs(dir.y));\n"
"  float2 len2 = float2(1 + (stretch - 1) * len, 1 - 0.5 * len);\n"
"  float lob = 0.5 - 0.29 * len, clp = 1 / lob, all = 0; float3 sum = 0;\n"
"  tap(sum, all, float2(0,-1) - p, dir, len2, lob, clp, b); tap(sum, all, float2(1,-1) - p, dir, len2, lob, clp, c);\n"
"  tap(sum, all, float2(-1,1) - p, dir, len2, lob, clp, i); tap(sum, all, float2(0,1) - p, dir, len2, lob, clp, j);\n"
"  tap(sum, all, float2(0,0) - p, dir, len2, lob, clp, f); tap(sum, all, float2(-1,0) - p, dir, len2, lob, clp, e);\n"
"  tap(sum, all, float2(1,1) - p, dir, len2, lob, clp, k); tap(sum, all, float2(2,1) - p, dir, len2, lob, clp, l);\n"
"  tap(sum, all, float2(2,0) - p, dir, len2, lob, clp, h); tap(sum, all, float2(1,0) - p, dir, len2, lob, clp, g);\n"
"  tap(sum, all, float2(1,2) - p, dir, len2, lob, clp, o); tap(sum, all, float2(0,2) - p, dir, len2, lob, clp, n);\n"
"  O[id.xy] = float4(clamp(sum / all, min(min(f, g), min(j, k)), max(max(f, g), max(j, k))), 1);\n"
"}\n"

"float4 cover(uint v : SV_VertexID) : SV_Position { return float4(v == 1 ? 3 : -1, v == 2 ? -3 : 1, 0, 1); }\n"

"float4 rcas(float4 pos : SV_Position) : SV_Target {\n"
"  int2 p = int2(pos.xy - at), last = int2(dst) - 1;\n"
"  float3 b = T[max(p - int2(0,1), 0)].rgb, d = T[max(p - int2(1,0), 0)].rgb, e = T[p].rgb, f = T[min(p + int2(1,0), last)].rgb, h = T[min(p + int2(0,1), last)].rgb;\n"
"  float3 lo = min(min(b, d), min(f, h)), hi = max(max(b, d), max(f, h));\n"
"  float3 amount = max(-min(lo, e) / max(4 * hi, 1e-4), (1 - max(hi, e)) / min(4 * lo - 4, -1e-4));\n"
"  float lobe = max(-0.1875, min(max(amount.r, max(amount.g, amount.b)), 0)) * sharp;\n"
// A lone bright or dark dot is compression noise more often than detail, and gets half the sharpening
"  float bl = lum(b), dl = lum(d), el = lum(e), fl = lum(f), hl = lum(h);\n"
"  float range = max(max(max(bl, dl), max(el, fl)), hl) - min(min(min(bl, dl), min(el, fl)), hl);\n"
"  lobe *= 1 - 0.5 * saturate(abs(0.25 * (bl + dl + fl + hl) - el) / max(range, 1e-4));\n"
"  return float4((lobe * (b + d + h + f) + e) / (4 * lobe + 1), 1);\n"
"}\n";

typedef struct {
	float src[2], dst[2], at[2], sharp, pad;
} FsrParams;

typedef struct {
	ID3D11Device *dev;
	ID3D11DeviceContext *ctx;
	ID3D11ComputeShader *easu;
	ID3D11VertexShader *cover;
	ID3D11PixelShader *rcas;
	ID3D11Buffer *params;
	ID3D11Texture2D *big;
	ID3D11ShaderResourceView *big_in;
	ID3D11UnorderedAccessView *big_out;
	int w, h;
	char error[160];
} Fsr;

static void fsr_close(Fsr *f)
{
	FG_RELEASE(f->easu);
	FG_RELEASE(f->cover);
	FG_RELEASE(f->rcas);
	FG_RELEASE(f->params);
	FG_RELEASE(f->big_in);
	FG_RELEASE(f->big_out);
	FG_RELEASE(f->big);
	f->dev = NULL;
	f->ctx = NULL;
	f->w = f->h = 0;
}

static bool fsr_open(Fsr *f, ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
	memset(f, 0, sizeof(*f));
	f->dev = dev;
	f->ctx = ctx;
	if(ID3D11Device_GetFeatureLevel(dev) < D3D_FEATURE_LEVEL_11_0)
	{
		snprintf(f->error, sizeof(f->error), "the graphics card is older than DirectX 11");
		return false;
	}
	ID3DBlob *cs = gpu_compile(fsr_hlsl, sizeof(fsr_hlsl) - 1, "easu", "cs_5_0", f->error, sizeof(f->error));
	ID3DBlob *vs = gpu_compile(fsr_hlsl, sizeof(fsr_hlsl) - 1, "cover", "vs_5_0", f->error, sizeof(f->error));
	ID3DBlob *ps = gpu_compile(fsr_hlsl, sizeof(fsr_hlsl) - 1, "rcas", "ps_5_0", f->error, sizeof(f->error));
	D3D11_BUFFER_DESC bd = { .ByteWidth = sizeof(FsrParams), .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_CONSTANT_BUFFER };
	bool ok = cs && vs && ps;
	if(ok && (FAILED(ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(cs), ID3D10Blob_GetBufferSize(cs), NULL, &f->easu))
		|| FAILED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vs), ID3D10Blob_GetBufferSize(vs), NULL, &f->cover))
		|| FAILED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps), NULL, &f->rcas))
		|| FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &f->params))))
	{
		snprintf(f->error, sizeof(f->error), "the graphics card refused the shaders");
		ok = false;
	}
	FG_RELEASE(cs);
	FG_RELEASE(vs);
	FG_RELEASE(ps);
	if(!ok)
		fsr_close(f);
	return ok;
}

// Draws the RGB picture `in` of src_w x src_h into `out`, enlarged to fill dest, black around it, and
// sharpened by `sharp` from 0 to 1. One that is dest's size already is only sharpened. With `ai` the network
// enlarges it instead of EASU.
// The caller holds the device's lock.
static bool fsr_draw(Fsr *f, ID3D11ShaderResourceView *in, int src_w, int src_h, ID3D11RenderTargetView *out, RECT dest, float sharp, Ai *ai)
{
	int w = dest.right - dest.left, h = dest.bottom - dest.top;
	bool enlarge = src_w != w || src_h != h;
	if(enlarge && (w != f->w || h != f->h))
	{
		FG_RELEASE(f->big_in);
		FG_RELEASE(f->big_out);
		FG_RELEASE(f->big);
		D3D11_TEXTURE2D_DESC td = { .Width = (UINT)w, .Height = (UINT)h, .MipLevels = 1, .ArraySize = 1, .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
			.SampleDesc = { 1, 0 }, .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
		if(FAILED(ID3D11Device_CreateTexture2D(f->dev, &td, NULL, &f->big))
			|| FAILED(ID3D11Device_CreateShaderResourceView(f->dev, (ID3D11Resource *)f->big, NULL, &f->big_in))
			|| FAILED(ID3D11Device_CreateUnorderedAccessView(f->dev, (ID3D11Resource *)f->big, NULL, &f->big_out)))
		{
			snprintf(f->error, sizeof(f->error), "the graphics card can't make a %dx%d texture", w, h);
			f->w = f->h = 0;
			return false;
		}
		f->w = w;
		f->h = h;
	}
	FsrParams p = { { (float)src_w, (float)src_h }, { (float)w, (float)h }, { (float)dest.left, (float)dest.top }, sharp, 0 };
	ID3D11ShaderResourceView *none = NULL;
	ID3D11UnorderedAccessView *no_out = NULL;
	ID3D11RenderTargetView *no_target = NULL;
	ID3D11DeviceContext_UpdateSubresource(f->ctx, (ID3D11Resource *)f->params, 0, NULL, &p, 0, 0);
	if(enlarge && ai)
	{
		if(!ai_enlarge(ai, in, src_w, src_h, f->big_out, w, h))
		{
			snprintf(f->error, sizeof(f->error), "%s", ai->error);
			return false;
		}
	}
	else if(enlarge)
	{
		ID3D11DeviceContext_CSSetShader(f->ctx, f->easu, NULL, 0);
		ID3D11DeviceContext_CSSetConstantBuffers(f->ctx, 0, 1, &f->params);
		ID3D11DeviceContext_CSSetUnorderedAccessViews(f->ctx, 0, 1, &f->big_out, NULL);
		ID3D11DeviceContext_CSSetShaderResources(f->ctx, 0, 1, &in);
		ID3D11DeviceContext_Dispatch(f->ctx, (UINT)(w + 7) / 8, (UINT)(h + 7) / 8, 1);
		ID3D11DeviceContext_CSSetShaderResources(f->ctx, 0, 1, &none);
		ID3D11DeviceContext_CSSetUnorderedAccessViews(f->ctx, 0, 1, &no_out, NULL);
	}

	static const float black[4] = { 0, 0, 0, 1 };
	D3D11_VIEWPORT view = { (float)dest.left, (float)dest.top, (float)w, (float)h, 0, 1 };
	ID3D11DeviceContext_ClearRenderTargetView(f->ctx, out, black);
	ID3D11DeviceContext_OMSetRenderTargets(f->ctx, 1, &out, NULL);
	ID3D11DeviceContext_RSSetViewports(f->ctx, 1, &view);
	ID3D11DeviceContext_IASetInputLayout(f->ctx, NULL);
	ID3D11DeviceContext_IASetPrimitiveTopology(f->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	ID3D11DeviceContext_VSSetShader(f->ctx, f->cover, NULL, 0);
	ID3D11DeviceContext_PSSetShader(f->ctx, f->rcas, NULL, 0);
	ID3D11DeviceContext_PSSetConstantBuffers(f->ctx, 0, 1, &f->params);
	ID3D11DeviceContext_PSSetShaderResources(f->ctx, 0, 1, enlarge ? &f->big_in : &in);
	ID3D11DeviceContext_Draw(f->ctx, 3, 0);
	ID3D11DeviceContext_PSSetShaderResources(f->ctx, 0, 1, &none);
	ID3D11DeviceContext_OMSetRenderTargets(f->ctx, 1, &no_target, NULL);
	return true;
}
