// AMD FidelityFX Super Resolution 1.0 (EASU + RCAS) for the Direct3D 11 video path.
// Included from main.c before GpuView.

#include <math.h>
#include <d3dcompiler.h>

typedef struct {
	ID3D11VertexShader *vs;
	ID3D11PixelShader *ps_easu;
	ID3D11PixelShader *ps_rcas;
	ID3D11Buffer *cb;
	ID3D11RasterizerState *rs;
	ID3D11Texture2D *src_tex;
	ID3D11ShaderResourceView *src_srv;
	ID3D11VideoProcessorOutputView *src_vpov;
	ID3D11Texture2D *easu_tex;
	ID3D11RenderTargetView *easu_rtv;
	ID3D11ShaderResourceView *easu_srv;
	ID3D11VideoProcessorOutputView *easu_vpov;
	ID3D11RenderTargetView *back_rtv;
	int src_w, src_h, dest_w, dest_h;
	bool ready, failed, logged;
} Fsr1State;

typedef struct {
	float con0[4];
	float con1[4];
} Fsr1Constants;

static const char fsr1_vs_hlsl[] =
	"float4 main(uint id : SV_VertexID) : SV_Position {\n"
	"    float2 uv = float2((id << 1) & 2, id & 2);\n"
	"    return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);\n"
	"}\n";

static const char fsr1_easu_hlsl[] =
	"cbuffer Fsr1CB : register(b0) {\n"
	"    float4 con0;\n" // (in_w/out_w, in_h/out_h, 0.5*in_w/out_w - 0.5, 0.5*in_h/out_h - 0.5)
	"    float4 con1;\n" // (in_w - 1, in_h - 1, 0, 0)
	"};\n"
	"Texture2D<float4> srcTex : register(t0);\n"
	"\n"
	"float3 FsrLoad(int2 p) {\n"
	"    int2 maxp = int2(con1.xy);\n"
	"    return srcTex.Load(int3(clamp(p, int2(0, 0), maxp), 0)).rgb;\n"
	"}\n"
	"\n"
	"float FsrLuma(float3 c) {\n"
	"    return c.b * 0.5 + (c.r * 0.5 + c.g);\n"
	"}\n"
	"\n"
	"void FsrEasuTap(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len, float lob, float clp, float3 c) {\n"
	"    float2 v;\n"
	"    v.x = (off.x * dir.x) + (off.y * dir.y);\n"
	"    v.y = (off.x * (-dir.y)) + (off.y * dir.x);\n"
	"    v *= len;\n"
	"    float d2 = min(dot(v, v), clp);\n"
	"    float wB = (2.0 / 5.0) * d2 - 1.0;\n"
	"    float wA = lob * d2 - 1.0;\n"
	"    wB *= wB;\n"
	"    wA *= wA;\n"
	"    wB = (25.0 / 16.0) * wB - (25.0 / 16.0 - 1.0);\n"
	"    float w = wB * wA;\n"
	"    aC += c * w;\n"
	"    aW += w;\n"
	"}\n"
	"\n"
	"void FsrEasuSet(inout float2 dir, inout float len, float2 pp, bool biS, bool biT, bool biU, bool biV,\n"
	"                float lA, float lB, float lC, float lD, float lE) {\n"
	"    float w = 0.0;\n"
	"    if (biS) w = (1.0 - pp.x) * (1.0 - pp.y);\n"
	"    if (biT) w = pp.x * (1.0 - pp.y);\n"
	"    if (biU) w = (1.0 - pp.x) * pp.y;\n"
	"    if (biV) w = pp.x * pp.y;\n"
	"    float dc = lD - lC;\n"
	"    float cb = lC - lB;\n"
	"    float lenX = max(abs(dc), abs(cb));\n"
	"    lenX = lenX > 0.0 ? rcp(lenX) : 0.0;\n"
	"    float dirX = lD - lB;\n"
	"    dir.x += dirX * w;\n"
	"    lenX = saturate(abs(dirX) * lenX);\n"
	"    lenX *= lenX;\n"
	"    len += lenX * w;\n"
	"    float ec = lE - lC;\n"
	"    float ca = lC - lA;\n"
	"    float lenY = max(abs(ec), abs(ca));\n"
	"    lenY = lenY > 0.0 ? rcp(lenY) : 0.0;\n"
	"    float dirY = lE - lA;\n"
	"    dir.y += dirY * w;\n"
	"    lenY = saturate(abs(dirY) * lenY);\n"
	"    lenY *= lenY;\n"
	"    len += lenY * w;\n"
	"}\n"
	"\n"
	"float4 main(float4 sv_pos : SV_Position) : SV_Target {\n"
	"    float2 pp = sv_pos.xy * con0.xy + con0.zw;\n"
	"    float2 fp = floor(pp);\n"
	"    pp -= fp;\n"
	"    int2 ip = int2(fp);\n"
	"\n"
	"    // 12-tap cross-4x4 neighborhood:\n"
	"    //     b c\n"
	"    //   e f g h\n"
	"    //   i j k l\n"
	"    //     n o\n"
	"    float3 cb = FsrLoad(ip + int2( 0, -1));\n"
	"    float3 cc = FsrLoad(ip + int2( 1, -1));\n"
	"    float3 ce = FsrLoad(ip + int2(-1,  0));\n"
	"    float3 cf = FsrLoad(ip + int2( 0,  0));\n"
	"    float3 cg = FsrLoad(ip + int2( 1,  0));\n"
	"    float3 ch = FsrLoad(ip + int2( 2,  0));\n"
	"    float3 ci = FsrLoad(ip + int2(-1,  1));\n"
	"    float3 cj = FsrLoad(ip + int2( 0,  1));\n"
	"    float3 ck = FsrLoad(ip + int2( 1,  1));\n"
	"    float3 cl = FsrLoad(ip + int2( 2,  1));\n"
	"    float3 cn = FsrLoad(ip + int2( 0,  2));\n"
	"    float3 co = FsrLoad(ip + int2( 1,  2));\n"
	"\n"
	"    float bL = FsrLuma(cb);\n"
	"    float cL = FsrLuma(cc);\n"
	"    float eL = FsrLuma(ce);\n"
	"    float fL = FsrLuma(cf);\n"
	"    float gL = FsrLuma(cg);\n"
	"    float hL = FsrLuma(ch);\n"
	"    float iL = FsrLuma(ci);\n"
	"    float jL = FsrLuma(cj);\n"
	"    float kL = FsrLuma(ck);\n"
	"    float lL = FsrLuma(cl);\n"
	"    float nL = FsrLuma(cn);\n"
	"    float oL = FsrLuma(co);\n"
	"\n"
	"    float2 dir = float2(0.0, 0.0);\n"
	"    float len = 0.0;\n"
	"    FsrEasuSet(dir, len, pp, true,  false, false, false, bL, eL, fL, gL, jL);\n"
	"    FsrEasuSet(dir, len, pp, false, true,  false, false, cL, fL, gL, hL, kL);\n"
	"    FsrEasuSet(dir, len, pp, false, false, true,  false, fL, iL, jL, kL, nL);\n"
	"    FsrEasuSet(dir, len, pp, false, false, false, true,  gL, jL, kL, lL, oL);\n"
	"\n"
	"    float2 dir2 = dir * dir;\n"
	"    float dirR = dir2.x + dir2.y;\n"
	"    bool zro = dirR < (1.0 / 32768.0);\n"
	"    dirR = rsqrt(max(dirR, 1.0 / 32768.0));\n"
	"    dir = zro ? float2(1.0, 0.0) : dir * dirR;\n"
	"    len = len * 0.5;\n"
	"    len *= len;\n"
	"    float stretch = (dir.x * dir.x + dir.y * dir.y) * rcp(max(abs(dir.x), abs(dir.y)));\n"
	"    float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);\n"
	"    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;\n"
	"    float clp = rcp(lob);\n"
	"\n"
	"    float3 min4 = min(min(cf, cg), min(cj, ck));\n"
	"    float3 max4 = max(max(cf, cg), max(cj, ck));\n"
	"\n"
	"    float3 aC = float3(0.0, 0.0, 0.0);\n"
	"    float aW = 0.0;\n"
	"    FsrEasuTap(aC, aW, float2( 0.0, -1.0) - pp, dir, len2, lob, clp, cb);\n"
	"    FsrEasuTap(aC, aW, float2( 1.0, -1.0) - pp, dir, len2, lob, clp, cc);\n"
	"    FsrEasuTap(aC, aW, float2(-1.0,  1.0) - pp, dir, len2, lob, clp, ci);\n"
	"    FsrEasuTap(aC, aW, float2( 0.0,  1.0) - pp, dir, len2, lob, clp, cj);\n"
	"    FsrEasuTap(aC, aW, float2( 1.0,  1.0) - pp, dir, len2, lob, clp, ck);\n"
	"    FsrEasuTap(aC, aW, float2( 2.0,  1.0) - pp, dir, len2, lob, clp, cl);\n"
	"    FsrEasuTap(aC, aW, float2( 2.0,  0.0) - pp, dir, len2, lob, clp, ch);\n"
	"    FsrEasuTap(aC, aW, float2( 1.0,  0.0) - pp, dir, len2, lob, clp, cg);\n"
	"    FsrEasuTap(aC, aW, float2( 0.0,  0.0) - pp, dir, len2, lob, clp, cf);\n"
	"    FsrEasuTap(aC, aW, float2(-1.0,  0.0) - pp, dir, len2, lob, clp, ce);\n"
	"    FsrEasuTap(aC, aW, float2( 0.0,  2.0) - pp, dir, len2, lob, clp, cn);\n"
	"    FsrEasuTap(aC, aW, float2( 1.0,  2.0) - pp, dir, len2, lob, clp, co);\n"
	"\n"
	"    float3 pix = clamp(aC * rcp(aW), min4, max4);\n"
	"    return float4(pix, 1.0);\n"
	"}\n";

static const char fsr1_rcas_hlsl[] =
	"#define FSR_RCAS_LIMIT 0.1875\n"
	"cbuffer Fsr1CB : register(b0) {\n"
	"    float4 con0;\n" // (sharp_scale, w - 1, h - 1, 0)
	"    float4 con1;\n" // (dest_left, dest_top, 0, 0)
	"};\n"
	"Texture2D<float4> srcTex : register(t0);\n"
	"\n"
	"float3 FsrLoad(int2 p) {\n"
	"    int2 maxp = int2(con0.yz);\n"
	"    return srcTex.Load(int3(clamp(p, int2(0, 0), maxp), 0)).rgb;\n"
	"}\n"
	"\n"
	"float FsrLuma(float3 c) {\n"
	"    return c.b * 0.5 + (c.r * 0.5 + c.g);\n"
	"}\n"
	"\n"
	"float4 main(float4 sv_pos : SV_Position) : SV_Target {\n"
	"    int2 sp = int2(sv_pos.xy) - int2(con1.xy);\n"
	"    float3 b = FsrLoad(sp + int2( 0, -1));\n"
	"    float3 d = FsrLoad(sp + int2(-1,  0));\n"
	"    float3 e = FsrLoad(sp);\n"
	"    float3 f = FsrLoad(sp + int2( 1,  0));\n"
	"    float3 h = FsrLoad(sp + int2( 0,  1));\n"
	"\n"
	"    float bL = FsrLuma(b);\n"
	"    float dL = FsrLuma(d);\n"
	"    float eL = FsrLuma(e);\n"
	"    float fL = FsrLuma(f);\n"
	"    float hL = FsrLuma(h);\n"
	"\n"
	"    float nz = 0.25 * (bL + dL + fL + hL) - eL;\n"
	"    float max4L = max(max(bL, dL), max(fL, hL));\n"
	"    float min4L = min(min(bL, dL), min(fL, hL));\n"
	"    float rangeL = max(max4L, eL) - min(min4L, eL);\n"
	"    nz = saturate(abs(nz) * rcp(max(rangeL, 1e-5)));\n"
	"    nz = -0.5 * nz + 1.0;\n"
	"\n"
	"    float3 mn4 = min(min(b, d), min(f, h));\n"
	"    float3 mx4 = max(max(b, d), max(f, h));\n"
	"    float2 peakC = float2(1.0, -4.0);\n"
	"    float3 hitMin = mn4 * rcp(max(4.0 * mx4, 1e-5));\n"
	"    float3 hitMax = (peakC.xxx - mx4) * rcp(min(4.0 * mn4 + peakC.yyy, -1e-5));\n"
	"    float3 lobeRGB = max(-hitMin, hitMax);\n"
	"    float lobe = max(-FSR_RCAS_LIMIT, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * con0.x;\n"
	"    lobe *= nz;\n"
	"\n"
	"    float3 c = (lobe * (b + d + f + h) + e) * rcp(4.0 * lobe + 1.0);\n"
	"    return float4(saturate(c), 1.0);\n"
	"}\n";

static void fsr1_release_targets(Fsr1State *f)
{
	if(f->src_vpov)
		ID3D11VideoProcessorOutputView_Release(f->src_vpov);
	if(f->src_srv)
		ID3D11ShaderResourceView_Release(f->src_srv);
	if(f->src_tex)
		ID3D11Texture2D_Release(f->src_tex);
	if(f->easu_vpov)
		ID3D11VideoProcessorOutputView_Release(f->easu_vpov);
	if(f->easu_srv)
		ID3D11ShaderResourceView_Release(f->easu_srv);
	if(f->easu_rtv)
		ID3D11RenderTargetView_Release(f->easu_rtv);
	if(f->easu_tex)
		ID3D11Texture2D_Release(f->easu_tex);
	if(f->back_rtv)
		ID3D11RenderTargetView_Release(f->back_rtv);
	f->src_vpov = NULL;
	f->src_srv = NULL;
	f->src_tex = NULL;
	f->easu_vpov = NULL;
	f->easu_srv = NULL;
	f->easu_rtv = NULL;
	f->easu_tex = NULL;
	f->back_rtv = NULL;
	f->src_w = f->src_h = f->dest_w = f->dest_h = 0;
}

static void fsr1_close(Fsr1State *f)
{
	fsr1_release_targets(f);
	if(f->rs)
		ID3D11RasterizerState_Release(f->rs);
	if(f->cb)
		ID3D11Buffer_Release(f->cb);
	if(f->ps_rcas)
		ID3D11PixelShader_Release(f->ps_rcas);
	if(f->ps_easu)
		ID3D11PixelShader_Release(f->ps_easu);
	if(f->vs)
		ID3D11VertexShader_Release(f->vs);
	memset(f, 0, sizeof(*f));
}

static ID3DBlob *fsr1_compile(pD3DCompile compile_fn, const char *src, size_t len, const char *target, const char *name)
{
	ID3DBlob *blob = NULL, *err = NULL;
	HRESULT hr = compile_fn(src, len, name, NULL, NULL, "main", target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &err);
	if(FAILED(hr))
	{
		const char *msg = err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "unknown";
		CHIAKI_LOGW(&g.log, "FSR 1 shader %s compile failed (0x%08lx): %s", name, (unsigned long)hr, msg);
		if(blob)
			ID3D10Blob_Release(blob);
		blob = NULL;
	}
	if(err)
		ID3D10Blob_Release(err);
	return blob;
}

static bool fsr1_init(Fsr1State *f, ID3D11Device *dev)
{
	if(f->ready)
		return true;
	if(f->failed)
		return false;

	HMODULE d3dc = LoadLibraryW(L"d3dcompiler_47.dll");
	if(!d3dc)
	{
		CHIAKI_LOGW(&g.log, "FSR 1 unavailable: d3dcompiler_47.dll not found");
		f->failed = true;
		return false;
	}
	pD3DCompile compile_fn = (pD3DCompile)(void *)GetProcAddress(d3dc, "D3DCompile");
	if(!compile_fn)
	{
		CHIAKI_LOGW(&g.log, "FSR 1 unavailable: D3DCompile not found");
		FreeLibrary(d3dc);
		f->failed = true;
		return false;
	}

	ID3DBlob *vs_blob = fsr1_compile(compile_fn, fsr1_vs_hlsl, sizeof(fsr1_vs_hlsl) - 1, "vs_4_0", "fsr1_vs");
	ID3DBlob *easu_blob = fsr1_compile(compile_fn, fsr1_easu_hlsl, sizeof(fsr1_easu_hlsl) - 1, "ps_4_0", "fsr1_easu");
	ID3DBlob *rcas_blob = fsr1_compile(compile_fn, fsr1_rcas_hlsl, sizeof(fsr1_rcas_hlsl) - 1, "ps_4_0", "fsr1_rcas");
	FreeLibrary(d3dc);

	bool ok = vs_blob && easu_blob && rcas_blob
		&& SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vs_blob), ID3D10Blob_GetBufferSize(vs_blob), NULL, &f->vs))
		&& SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(easu_blob), ID3D10Blob_GetBufferSize(easu_blob), NULL, &f->ps_easu))
		&& SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(rcas_blob), ID3D10Blob_GetBufferSize(rcas_blob), NULL, &f->ps_rcas));

	if(vs_blob)
		ID3D10Blob_Release(vs_blob);
	if(easu_blob)
		ID3D10Blob_Release(easu_blob);
	if(rcas_blob)
		ID3D10Blob_Release(rcas_blob);

	if(ok)
	{
		D3D11_BUFFER_DESC cbd = {
			.ByteWidth = sizeof(Fsr1Constants),
			.Usage = D3D11_USAGE_DYNAMIC,
			.BindFlags = D3D11_BIND_CONSTANT_BUFFER,
			.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE,
		};
		D3D11_RASTERIZER_DESC rsd = {
			.FillMode = D3D11_FILL_SOLID,
			.CullMode = D3D11_CULL_NONE,
			.DepthClipEnable = FALSE,
		};
		ok = SUCCEEDED(ID3D11Device_CreateBuffer(dev, &cbd, NULL, &f->cb))
			&& SUCCEEDED(ID3D11Device_CreateRasterizerState(dev, &rsd, &f->rs));
	}

	if(!ok)
	{
		CHIAKI_LOGW(&g.log, "FSR 1 shader/state creation failed");
		fsr1_close(f);
		f->failed = true;
		return false;
	}

	f->ready = true;
	return true;
}

static bool fsr1_prepare(Fsr1State *f, ID3D11Device *dev, ID3D11VideoDevice *vdev,
	ID3D11VideoProcessorEnumerator *vpe, IDXGISwapChain *swap,
	int src_w, int src_h, int dest_w, int dest_h, bool upscale)
{
	fsr1_release_targets(f);
	if(dest_w <= 0 || dest_h <= 0 || src_w <= 0 || src_h <= 0)
		return false;

	D3D11_TEXTURE2D_DESC td = {
		.Width = (UINT)src_w,
		.Height = (UINT)src_h,
		.MipLevels = 1,
		.ArraySize = 1,
		.Format = DXGI_FORMAT_B8G8R8A8_UNORM,
		.SampleDesc = { 1, 0 },
		.Usage = D3D11_USAGE_DEFAULT,
		.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
	};
	D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC vpovd = { .ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D };

	if(upscale)
	{
		if(FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &f->src_tex))
			|| FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)f->src_tex, NULL, &f->src_srv))
			|| FAILED(ID3D11VideoDevice_CreateVideoProcessorOutputView(vdev, (ID3D11Resource *)f->src_tex, vpe, &vpovd, &f->src_vpov)))
		{
			fsr1_release_targets(f);
			return false;
		}
	}

	td.Width = (UINT)dest_w;
	td.Height = (UINT)dest_h;
	if(FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &f->easu_tex))
		|| FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)f->easu_tex, NULL, &f->easu_rtv))
		|| FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)f->easu_tex, NULL, &f->easu_srv)))
	{
		fsr1_release_targets(f);
		return false;
	}
	if(!upscale && FAILED(ID3D11VideoDevice_CreateVideoProcessorOutputView(vdev, (ID3D11Resource *)f->easu_tex, vpe, &vpovd, &f->easu_vpov)))
	{
		fsr1_release_targets(f);
		return false;
	}

	ID3D11Texture2D *back = NULL;
	if(FAILED(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
	{
		fsr1_release_targets(f);
		return false;
	}
	HRESULT hr = ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, NULL, &f->back_rtv);
	ID3D11Texture2D_Release(back);
	if(FAILED(hr))
	{
		fsr1_release_targets(f);
		return false;
	}

	f->src_w = src_w;
	f->src_h = src_h;
	f->dest_w = dest_w;
	f->dest_h = dest_h;
	return true;
}

static void fsr1_set_cb(ID3D11DeviceContext *ctx, ID3D11Buffer *cb, const Fsr1Constants *c)
{
	D3D11_MAPPED_SUBRESOURCE map;
	if(SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
	{
		memcpy(map.pData, c, sizeof(*c));
		ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)cb, 0);
	}
}

static void fsr1_run(Fsr1State *f, ID3D11DeviceContext *ctx, int src_w, int src_h, int out_w, int out_h, RECT dest, bool upscale, int sharp_pct)
{
	ID3D11ShaderResourceView *null_srv = NULL;
	ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &null_srv);
	ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);

	ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
	ID3D11DeviceContext_VSSetShader(ctx, f->vs, NULL, 0);
	ID3D11DeviceContext_RSSetState(ctx, f->rs);
	ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffff);
	ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
	ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &f->cb);

	int dest_w = dest.right - dest.left;
	int dest_h = dest.bottom - dest.top;

	if(upscale)
	{
		float sx = (float)src_w / (float)dest_w;
		float sy = (float)src_h / (float)dest_h;
		Fsr1Constants c = {
			.con0 = { sx, sy, 0.5f * sx - 0.5f, 0.5f * sy - 0.5f },
			.con1 = { (float)(src_w - 1), (float)(src_h - 1), 0.0f, 0.0f },
		};
		fsr1_set_cb(ctx, f->cb, &c);
		D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)dest_w, (float)dest_h, 0.0f, 1.0f };
		ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
		ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &f->easu_rtv, NULL);
		ID3D11DeviceContext_PSSetShader(ctx, f->ps_easu, NULL, 0);
		ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &f->src_srv);
		ID3D11DeviceContext_Draw(ctx, 3, 0);
		ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &null_srv);
		ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);
	}

	if(dest.left > 0 || dest.top > 0 || dest.right < out_w || dest.bottom < out_h)
	{
		static const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		ID3D11DeviceContext_ClearRenderTargetView(ctx, f->back_rtv, black);
	}

	float sharp_scale = sharp_pct <= 0 ? 0.0f : exp2f(-2.0f * (1.0f - (float)sharp_pct / 100.0f));
	Fsr1Constants c = {
		.con0 = { sharp_scale, (float)(dest_w - 1), (float)(dest_h - 1), 0.0f },
		.con1 = { (float)dest.left, (float)dest.top, 0.0f, 0.0f },
	};
	fsr1_set_cb(ctx, f->cb, &c);
	D3D11_VIEWPORT vp = { (float)dest.left, (float)dest.top, (float)dest_w, (float)dest_h, 0.0f, 1.0f };
	ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
	ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &f->back_rtv, NULL);
	ID3D11DeviceContext_PSSetShader(ctx, f->ps_rcas, NULL, 0);
	ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &f->easu_srv);
	ID3D11DeviceContext_Draw(ctx, 3, 0);

	ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &null_srv);
	ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);
}
