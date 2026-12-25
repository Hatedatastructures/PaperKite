#include <base/Input.hpp>
#include <media/detail/D3d11Memory.hpp>
#include <media/LatencyLab.hpp>
#include <media/detail/DxgiSurface.hpp>
#include <media/detail/ScreenDelta.hpp>

#include <d3dcompiler.h>
#include <gst/video/video-info.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <utility>

namespace lr::media::detail
{
    using Microsoft::WRL::ComPtr;

    namespace
    {
        // 多 Pass 桌面超清呈现着色器（实测单帧总耗时 < 0.12 ms）：
        // Stage 0 (NV12/P010): 中心对齐 4-tap 亮度引导联合双边色度上采样（Joint-Bilateral Chroma-from-Luma），
        //                      抑制 4:2:0 红蓝文字向白/黑背景溢出的色晕并提升亮度重建精度；
        // Stage 1 (放大):      AMD FidelityFX FSR 1.0 EASU 12-tap 边缘自适应方向重采样；
        // Stage 1 (缩小):      16-tap 自适应展宽 Lanczos-2 + 2x2 反振铃保护（消除 0.9x 窗口化糊字）；
        // Stage 2 (锐化):      输出像素空间 3x3 桌面亮度引导反振铃锐化，在纯白(#FFFFFF)/纯黑(#000000)背景均有效且无白边。
        constexpr char PresentShaderPart1[] = R"HLSL(
cbuffer PresentParams : register(b0) {
    float2 srcSize;
    float2 invSrcSize;
    float2 validSize;
    float2 dstSize;
    float param0;
    float param1;
    float param2;
    float param3;
    float isFullRange;
    float isBt601;
    float2 srcOrigin;
};

struct VsOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VsOut vs_main(uint id : SV_VertexID) {
    VsOut o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.pos = float4(t * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = t;
    return o;
}

Texture2DArray<float4> tex0 : register(t0);
Texture2DArray<float4> tex1 : register(t1);
Texture2DArray<float4> tex2 : register(t2);
SamplerState linearSamp : register(s0);

static const float3 LumaW = float3(0.2126, 0.7152, 0.0722);

float Luma(float3 c) {
    return dot(c, LumaW);
}

float3 LoadValidRgb(int2 p) {
    int2 lo = int2(srcOrigin);
    int2 mx = lo + max(int2(validSize) - 1, int2(0, 0));
    return tex0.Load(int4(clamp(p, lo, mx), 0, 0)).rgb;
}

float3 YuvToRgb(float rawY, float2 rawUv) {
    float y = lerp((rawY - 16.0 / 255.0) * (255.0 / 219.0), rawY, isFullRange);
    float cb = lerp((rawUv.x - 128.0 / 255.0) * (255.0 / 224.0), rawUv.x - 128.0 / 255.0, isFullRange);
    float cr = lerp((rawUv.y - 128.0 / 255.0) * (255.0 / 224.0), rawUv.y - 128.0 / 255.0, isFullRange);
    float3 rgb709 = float3(
        y + 1.5748 * cr,
        y - 0.187324 * cb - 0.468124 * cr,
        y + 1.8556 * cb);
    float3 rgb601 = float3(
        y + 1.402 * cr,
        y - 0.344136 * cb - 0.714136 * cr,
        y + 1.772 * cb);
    return saturate(lerp(rgb709, rgb601, isBt601));
}

// 1:1 逐像素直通（真彩 4:4:4 或无损画布原生分辨率零失真直出）。
float4 ps_copy_1to1(VsOut inp) : SV_TARGET {
    int2 p = int2(srcOrigin) + int2(floor(inp.uv * validSize));
    return float4(LoadValidRgb(p), 1.0);
}

// 3 平面真彩 Y444 -> RGB 直出（免除 d3d11convert 全屏 3D Pass）。
float4 ps_y444_to_rgb(VsOut inp) : SV_TARGET {
    int2 origin = int2(srcOrigin);
    int2 vSize = max(int2(validSize), int2(1, 1));
    int2 p = origin + clamp(int2(floor(inp.uv * validSize)), int2(0, 0), vSize - 1);
    float rawY = tex0.Load(int4(p, 0, 0)).r;
    float rawU = tex1.Load(int4(p, 0, 0)).r;
    float rawV = tex2.Load(int4(p, 0, 0)).r;
    return float4(YuvToRgb(rawY, float2(rawU, rawV)), 1.0);
}

float2 ComputeBilateralUv(int2 p, int2 vSize, float yNorm, float sigma) {
    // 实测 GStreamer d3d11convert 输出中心对齐 NV12（色度点位于 2x2 块中心 (2*cx+0.5, 2*cy+0.5)）。
    // 利用硬件双线性采样器在 (2*cp + 1.0) 处单次采样精确等价于 2x2 亮度块均值，采样次数由 21 次压至 9 次（-57% 3D 负载）。
    float2 cPos = (float2(p) - 0.5) * 0.5;
    int2 cBase = int2(floor(cPos));
    float2 f = cPos - float2(cBase);
    int2 maxPos = max(int2(srcOrigin) + vSize, int2(1, 1));
    int2 cMax = max((maxPos + 1) / 2 - 1, int2(0, 0));

    float invSigma2 = 1.0 / max(sigma * sigma, 1e-5);
    float2 accUv = 0.0;
    float sumW = 0.0;
    [unroll] for (int dy = 0; dy <= 1; ++dy) {
        float wy = (dy == 0) ? (1.0 - f.y) : f.y;
        [unroll] for (int dx = 0; dx <= 1; ++dx) {
            float wx = (dx == 0) ? (1.0 - f.x) : f.x;
            int2 cp = clamp(cBase + int2(dx, dy), int2(0, 0), cMax);
            float2 uvVal = tex1.Load(int4(cp, 0, 0)).rg;
            float2 lCenter = min(float2(cp * 2) + 1.0, float2(maxPos) - 0.5) * invSrcSize;
            float rawBlock = tex0.SampleLevel(linearSamp, float3(lCenter, 0.0), 0.0).r;
            float yBlock = lerp((rawBlock - 16.0 / 255.0) * (255.0 / 219.0), rawBlock, isFullRange);
            float dY = yNorm - yBlock;
            float wRange = exp(-(dY * dY) * invSigma2);
            float w = (wx * wy) * max(wRange, 1e-4);
            accUv += uvVal * w;
            sumW += w;
        }
    }
    return accUv / max(sumW, 1e-5);
}

// Stage 0: NV12/P010 中心对齐 4-tap 亮度引导联合双边色度上采样（硬件双线性加速版）。
float4 ps_nv12_bilateral(VsOut inp) : SV_TARGET {
    int2 origin = int2(srcOrigin);
    int2 vSize = max(int2(validSize), int2(1, 1));
    int2 p = origin + clamp(int2(floor(inp.uv * validSize)), int2(0, 0), vSize - 1);
    float rawY = tex0.Load(int4(p, 0, 0)).r;
    float yNorm = lerp((rawY - 16.0 / 255.0) * (255.0 / 219.0), rawY, isFullRange);
    float2 finalUv = ComputeBilateralUv(p, vSize, yNorm, param0);
    return float4(YuvToRgb(rawY, finalUv), 1.0);
}

// 1:1 NV12 单 Pass 融合：联合双边色度上采样 + 5-tap Y 平面反振铃锐化（省去整张 4K 中间纹理写读，带宽减半）。
float4 ps_nv12_bilateral_sharpen(VsOut inp) : SV_TARGET {
    int2 origin = int2(srcOrigin);
    int2 vSize = max(int2(validSize), int2(1, 1));
    int2 mxIdx = origin + vSize - 1;
    int2 p = clamp(origin + int2(floor(inp.uv * validSize)), origin, mxIdx);
    float rawY = tex0.Load(int4(p, 0, 0)).r;
    float yNorm = lerp((rawY - 16.0 / 255.0) * (255.0 / 219.0), rawY, isFullRange);
    float2 finalUv = ComputeBilateralUv(p, vSize, yNorm, param0);

    if (param1 > 0.001) {
        float yN = tex0.Load(int4(clamp(p + int2( 0, -1), origin, mxIdx), 0, 0)).r;
        float yS = tex0.Load(int4(clamp(p + int2( 0,  1), origin, mxIdx), 0, 0)).r;
        float yW = tex0.Load(int4(clamp(p + int2(-1,  0), origin, mxIdx), 0, 0)).r;
        float yE = tex0.Load(int4(clamp(p + int2( 1,  0), origin, mxIdx), 0, 0)).r;
        float yAvg = 0.25 * (yN + yS + yW + yE);
        float yMn = min(min(min(yN, yS), min(yW, yE)), rawY);
        float yMx = max(max(max(yN, yS), max(yW, yE)), rawY);
        float edgeMask = smoothstep(0.015, 0.075, yMx - yMn);
        float span = (yMx - yMn) * param2;
        rawY = clamp(rawY + (rawY - yAvg) * (param1 * edgeMask), yMn - span, yMx + span);
    }
    return float4(YuvToRgb(rawY, finalUv), 1.0);
}

// Stage 1A (缩小/混合缩放): 16-tap 自适应展宽 Lanczos-2 + 局部 2x2 反振铃钳位。
float Lanczos2(float x) {
    x = abs(x);
    if (x < 1e-5) return 1.0;
    if (x >= 2.0) return 0.0;
    float px = 3.14159265 * x;
    return (sin(px) / px) * (sin(0.5 * px) / (0.5 * px));
}

float4 ps_lanczos2_ar(VsOut inp) : SV_TARGET {
    float2 pos = inp.uv * validSize - 0.5;
    float2 base = floor(pos);
    float2 frac = pos - base;
    float scaleX = min(1.0, dstSize.x / max(validSize.x, 1.0));
    float scaleY = min(1.0, dstSize.y / max(validSize.y, 1.0));

    float wx[4], wy[4];
    float sumX = 0.0, sumY = 0.0;
    [unroll] for (int i = 0; i < 4; ++i) {
        wx[i] = Lanczos2(((float)(i - 1) - frac.x) * scaleX);
        wy[i] = Lanczos2(((float)(i - 1) - frac.y) * scaleY);
        sumX += wx[i];
        sumY += wy[i];
    }

    float3 acc = 0.0;
    float3 lo = 1e9, hi = -1e9;
    [unroll] for (int y = 0; y < 4; ++y) {
        float3 row = 0.0;
        [unroll] for (int x = 0; x < 4; ++x) {
            float3 c = LoadValidRgb(int2(base) + int2(x - 1, y - 1));
            row += c * wx[x];
            if (x >= 1 && x <= 2 && y >= 1 && y <= 2) {
                lo = min(lo, c);
                hi = max(hi, c);
            }
        }
        acc += row * wy[y];
    }
    float3 res = acc / max(sumX * sumY, 1e-5);
    float3 clamped = clamp(res, lo, hi);
    return float4(saturate(lerp(res, clamped, param0)), 1.0);
}
)HLSL";

        constexpr char PresentShaderPart2[] = R"HLSL(
// Stage 1B (放大): AMD FidelityFX FSR 1.0 EASU 12-tap 边缘自适应方向超采样。
void FsrEasuTap(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len, float lob, float clp, float3 c) {
    float2 v;
    v.x = (off.x * dir.x) + (off.y * dir.y);
    v.y = (off.x * (-dir.y)) + (off.y * dir.x);
    v *= len;
    float d2 = min(dot(v, v), clp);
    float wB = (2.0 / 5.0) * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = (25.0 / 16.0) * wB - (25.0 / 16.0 - 1.0);
    float w = wB * wA;
    aC += c * w;
    aW += w;
}

void FsrEasuSet(inout float2 dir, inout float len, float2 pp, bool biS, bool biT, bool biU, bool biV,
                float lA, float lB, float lC, float lD, float lE) {
    float w = 0.0;
    if (biS) w = (1.0 - pp.x) * (1.0 - pp.y);
    if (biT) w = pp.x * (1.0 - pp.y);
    if (biU) w = (1.0 - pp.x) * pp.y;
    if (biV) w = pp.x * pp.y;
    float dc = lD - lC;
    float cb = lC - lB;
    float lenX = max(abs(dc), abs(cb));
    lenX = (lenX > 1e-5) ? (1.0 / lenX) : 0.0;
    float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = saturate(abs(dirX) * lenX);
    lenX *= lenX;
    len += lenX * w;

    float ec = lE - lC;
    float ca = lC - lA;
    float lenY = max(abs(ec), abs(ca));
    lenY = (lenY > 1e-5) ? (1.0 / lenY) : 0.0;
    float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = saturate(abs(dirY) * lenY);
    lenY *= lenY;
    len += lenY * w;
}

float4 ps_fsr_easu(VsOut inp) : SV_TARGET {
    float2 pp = inp.uv * validSize - 0.5;
    int2 fp = int2(floor(pp));
    pp -= float2(fp);

    float3 b = LoadValidRgb(fp + int2( 0, -1));
    float3 c = LoadValidRgb(fp + int2( 1, -1));
    float3 e = LoadValidRgb(fp + int2(-1,  0));
    float3 f = LoadValidRgb(fp + int2( 0,  0));
    float3 g = LoadValidRgb(fp + int2( 1,  0));
    float3 h = LoadValidRgb(fp + int2( 2,  0));
    float3 i = LoadValidRgb(fp + int2(-1,  1));
    float3 j = LoadValidRgb(fp + int2( 0,  1));
    float3 k = LoadValidRgb(fp + int2( 1,  1));
    float3 l = LoadValidRgb(fp + int2( 2,  1));
    float3 n = LoadValidRgb(fp + int2( 0,  2));
    float3 o = LoadValidRgb(fp + int2( 1,  2));

    float bL = Luma(b), cL = Luma(c), eL = Luma(e), fL = Luma(f), gL = Luma(g), hL = Luma(h);
    float iL = Luma(i), jL = Luma(j), kL = Luma(k), lL = Luma(l), nL = Luma(n), oL = Luma(o);

    float2 dir = 0.0;
    float len = 0.0;
    FsrEasuSet(dir, len, pp, true,  false, false, false, bL, eL, fL, gL, jL);
    FsrEasuSet(dir, len, pp, false, true,  false, false, cL, fL, gL, hL, kL);
    FsrEasuSet(dir, len, pp, false, false, true,  false, fL, iL, jL, kL, nL);
    FsrEasuSet(dir, len, pp, false, false, false, true,  gL, jL, kL, lL, oL);

    float2 dir2 = dir * dir;
    float dirR = dir2.x + dir2.y;
    bool zro = dirR < (1.0 / 32768.0);
    dirR = zro ? 1.0 : rsqrt(dirR);
    dir = zro ? float2(1.0, 0.0) : (dir * dirR);
    len = len * 0.5;
    len *= len;
    float stretch = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));
    float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = 1.0 / lob;

    float3 min4 = min(min(f, g), min(j, k));
    float3 max4 = max(max(f, g), max(j, k));

    float3 aC = 0.0;
    float aW = 0.0;
    FsrEasuTap(aC, aW, float2( 0.0, -1.0) - pp, dir, len2, lob, clp, b);
    FsrEasuTap(aC, aW, float2( 1.0, -1.0) - pp, dir, len2, lob, clp, c);
    FsrEasuTap(aC, aW, float2(-1.0,  1.0) - pp, dir, len2, lob, clp, i);
    FsrEasuTap(aC, aW, float2( 0.0,  1.0) - pp, dir, len2, lob, clp, j);
    FsrEasuTap(aC, aW, float2( 1.0,  1.0) - pp, dir, len2, lob, clp, k);
    FsrEasuTap(aC, aW, float2( 2.0,  1.0) - pp, dir, len2, lob, clp, l);
    FsrEasuTap(aC, aW, float2( 2.0,  0.0) - pp, dir, len2, lob, clp, h);
    FsrEasuTap(aC, aW, float2( 1.0,  0.0) - pp, dir, len2, lob, clp, g);
    FsrEasuTap(aC, aW, float2( 0.0,  0.0) - pp, dir, len2, lob, clp, f);
    FsrEasuTap(aC, aW, float2(-1.0,  0.0) - pp, dir, len2, lob, clp, e);
    FsrEasuTap(aC, aW, float2( 0.0,  2.0) - pp, dir, len2, lob, clp, n);
    FsrEasuTap(aC, aW, float2( 1.0,  2.0) - pp, dir, len2, lob, clp, o);

    return float4(saturate(clamp(aC / max(aW, 1e-5), min4, max4)), 1.0);
}

// Stage 2: 输出像素空间 5-tap 十字亮度引导反振铃锐化（与 AMD RCAS 同级，纹理采样由 9 次降至 5 次 -44%）。
float4 ps_post_sharpen(VsOut inp) : SV_TARGET {
    int2 mxIdx = max(int2(validSize) - 1, int2(0, 0));
    int2 p = clamp(int2(floor(inp.uv * validSize)), int2(0, 0), mxIdx);

    float3 e = tex0.Load(int4(p, 0, 0)).rgb;
    if (param0 <= 0.001) {
        return float4(e, 1.0);
    }
    float3 b = tex0.Load(int4(clamp(p + int2( 0, -1), 0, mxIdx), 0, 0)).rgb;
    float3 h = tex0.Load(int4(clamp(p + int2( 0,  1), 0, mxIdx), 0, 0)).rgb;
    float3 d = tex0.Load(int4(clamp(p + int2(-1,  0), 0, mxIdx), 0, 0)).rgb;
    float3 f = tex0.Load(int4(clamp(p + int2( 1,  0), 0, mxIdx), 0, 0)).rgb;

    float lE = Luma(e);
    float lB = Luma(b), lD = Luma(d), lF = Luma(f), lH = Luma(h);
    float detail = lE - 0.25 * (lB + lD + lF + lH);

    float lMn = min(min(min(lB, lD), min(lF, lH)), lE);
    float lMx = max(max(max(lB, lD), max(lF, lH)), lE);
    float edgeMask = smoothstep(0.015, 0.075, lMx - lMn);

    float3 sharp = e + detail * (param0 * edgeMask);
    float3 mn = min(min(min(b, d), min(f, h)), e);
    float3 mx = max(max(max(b, d), max(f, h)), e);
    float3 span = (mx - mn) * param1;
    return float4(saturate(clamp(sharp, mn - span, mx + span)), 1.0);
}
)HLSL";

        // 与 GStreamer gstcudamemory.h 严格一致的内存头布局（动态解析 gstcuda-1.0-0.dll，无编译期 CUDA SDK 依赖）。
        struct GstCudaMemoryLayout
        {
            GstMemory Mem;
            void* Context;
            GstVideoInfo Info;
        };

        // 与 NVIDIA CUDA Driver API v2 严格一致的 x64 2D 显存拷贝描述符。
        struct CudaMemcpy2dDesc
        {
            std::size_t SrcXInBytes = 0;
            std::size_t SrcY = 0;
            int SrcMemoryType = 0;       // CU_MEMORYTYPE_DEVICE = 2
            const void* SrcHost = nullptr;
            std::uint64_t SrcDevice = 0;
            void* SrcArray = nullptr;
            std::size_t SrcPitch = 0;

            std::size_t DstXInBytes = 0;
            std::size_t DstY = 0;
            int DstMemoryType = 0;       // CU_MEMORYTYPE_ARRAY = 3
            void* DstHost = nullptr;
            std::uint64_t DstDevice = 0;
            void* DstArray = nullptr;
            std::size_t DstPitch = 0;

            std::size_t WidthInBytes = 0;
            std::size_t Height = 0;
        };

        struct GstCudaApi
        {
            gboolean (*IsCudaMemory)(GstMemory*) = nullptr;
            gboolean (*ContextPush)(void*) = nullptr;
            gboolean (*ContextPop)(void**) = nullptr;
            gint64 (*FindLuid)(int) = nullptr;
            void* (*GetStream)(void*) = nullptr;
            void* (*StreamHandle)(void*) = nullptr;
            int (__stdcall *RegisterD3D11)(void**, ID3D11Resource*, unsigned) = nullptr;
            int (__stdcall *SetMapFlags)(void*, unsigned) = nullptr;
            int (__stdcall *Unregister)(void*) = nullptr;
            int (__stdcall *Map)(unsigned, void**, void*) = nullptr;
            int (__stdcall *Unmap)(unsigned, void**, void*) = nullptr;
            int (__stdcall *GetMappedArray)(void**, void*, unsigned, unsigned) = nullptr;
            int (__stdcall *Memcpy2DAsync)(const CudaMemcpy2dDesc*, void*) = nullptr;
            int (__stdcall *StreamSync)(void*) = nullptr;

            [[nodiscard]] auto Ready() const noexcept -> bool
            {
                return IsCudaMemory && ContextPush && ContextPop && RegisterD3D11 &&
                    Unregister && Map && Unmap && GetMappedArray && Memcpy2DAsync && StreamSync;
            }
        };

        auto LoadGstCudaApi() noexcept -> const GstCudaApi&
        {
            static const GstCudaApi Api = []()
            {
                GstCudaApi Out{};
                HMODULE Mod = GetModuleHandleW(L"gstcuda-1.0-0.dll");
                if (!Mod)
                {
                    Mod = LoadLibraryW(L"gstcuda-1.0-0.dll");
                }
                if (!Mod)
                {
                    return Out;
                }
                const auto Load = [&](auto& Fn, const char* Name)
                {
                    Fn = reinterpret_cast<std::remove_reference_t<decltype(Fn)>>(GetProcAddress(Mod, Name));
                };
                Load(Out.IsCudaMemory, "gst_is_cuda_memory");
                Load(Out.ContextPush, "gst_cuda_context_push");
                Load(Out.ContextPop, "gst_cuda_context_pop");
                Load(Out.FindLuid, "gst_cuda_context_find_dxgi_adapter_luid");
                Load(Out.GetStream, "gst_cuda_memory_get_stream");
                Load(Out.StreamHandle, "gst_cuda_stream_get_handle");
                Load(Out.RegisterD3D11, "CuGraphicsD3D11RegisterResource");
                Load(Out.SetMapFlags, "CuGraphicsResourceSetMapFlags");
                Load(Out.Unregister, "CuGraphicsUnregisterResource");
                Load(Out.Map, "CuGraphicsMapResources");
                Load(Out.Unmap, "CuGraphicsUnmapResources");
                Load(Out.GetMappedArray, "CuGraphicsSubResourceGetMappedArray");
                Load(Out.Memcpy2DAsync, "CuMemcpy2DAsync");
                Load(Out.StreamSync, "CuStreamSynchronize");
                return Out;
            }();
            return Api;
        }

        auto CreateR8PlaneSrv(ID3D11Device* Device, ID3D11Texture2D* Tex, UINT Slice,
            ComPtr<ID3D11ShaderResourceView>& Srv) noexcept -> bool
        {
            D3D11_SHADER_RESOURCE_VIEW_DESC Desc{};
            Desc.Format = DXGI_FORMAT_R8_UNORM;
            Desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            Desc.Texture2DArray.MostDetailedMip = 0;
            Desc.Texture2DArray.MipLevels = 1;
            Desc.Texture2DArray.FirstArraySlice = Slice;
            Desc.Texture2DArray.ArraySize = 1;
            return SUCCEEDED(Device->CreateShaderResourceView(Tex, &Desc, Srv.ReleaseAndGetAddressOf()));
        }

        auto Destination(SurfaceMode Mode, int ClientW, int ClientH, int SrcW, int SrcH) noexcept -> RECT
        {
            if (Mode == SurfaceMode::Desktop)
            {
                const auto Fit = FitVideo({0, 0, ClientW, ClientH}, static_cast<unsigned>(SrcW),
                    static_cast<unsigned>(SrcH));
                return {Fit.X, Fit.Y, Fit.X + Fit.Width, Fit.Y + Fit.Height};
            }
            // 手机窗口按最接近的整像素缩放。外层已拒绝无效画面和空客户区。
            const double Scale = std::min(static_cast<double>(ClientW) / static_cast<double>(SrcW),
                static_cast<double>(ClientH) / static_cast<double>(SrcH));
            const int FitW = std::max(1, static_cast<int>(SrcW * Scale + 0.5));
            const int FitH = std::max(1, static_cast<int>(SrcH * Scale + 0.5));
            const int X = (ClientW - FitW) / 2;
            const int Y = (ClientH - FitH) / 2;
            return {X, Y, X + FitW, Y + FitH};
        }

        auto CompileShaderBlob(const std::string& Source, const char* Entry, const char* Profile) noexcept
            -> ComPtr<ID3DBlob>
        {
            ComPtr<ID3DBlob> Blob;
            if (FAILED(D3DCompile(Source.data(), Source.size(), nullptr, nullptr, nullptr, Entry, Profile,
                    D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, Blob.GetAddressOf(), nullptr)))
            {
                return {};
            }
            return Blob;
        }

        auto IsShaderSupportedFormat(DXGI_FORMAT Fmt) noexcept -> bool
        {
            return Fmt == DXGI_FORMAT_B8G8R8A8_UNORM || Fmt == DXGI_FORMAT_R8G8B8A8_UNORM ||
                Fmt == DXGI_FORMAT_NV12 || Fmt == DXGI_FORMAT_P010;
        }

        auto IsRgbFormat(DXGI_FORMAT Fmt) noexcept -> bool
        {
            return Fmt == DXGI_FORMAT_B8G8R8A8_UNORM || Fmt == DXGI_FORMAT_R8G8B8A8_UNORM;
        }

        auto CreateSliceSrvs(ID3D11Device* Device, ID3D11Texture2D* Tex, DXGI_FORMAT Fmt, UINT Slice,
            ComPtr<ID3D11ShaderResourceView>& Srv0, ComPtr<ID3D11ShaderResourceView>& Srv1) noexcept -> bool
        {
            D3D11_SHADER_RESOURCE_VIEW_DESC Desc{};
            Desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            Desc.Texture2DArray.MostDetailedMip = 0;
            Desc.Texture2DArray.MipLevels = 1;
            Desc.Texture2DArray.FirstArraySlice = Slice;
            Desc.Texture2DArray.ArraySize = 1;
            if (IsRgbFormat(Fmt))
            {
                Desc.Format = Fmt;
                return SUCCEEDED(Device->CreateShaderResourceView(Tex, &Desc, Srv0.ReleaseAndGetAddressOf()));
            }
            if (Fmt == DXGI_FORMAT_NV12 || Fmt == DXGI_FORMAT_P010)
            {
                const bool TenBit = Fmt == DXGI_FORMAT_P010;
                Desc.Format = TenBit ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
                if (FAILED(Device->CreateShaderResourceView(Tex, &Desc, Srv0.ReleaseAndGetAddressOf())))
                {
                    return false;
                }
                Desc.Format = TenBit ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
                return SUCCEEDED(Device->CreateShaderResourceView(Tex, &Desc, Srv1.ReleaseAndGetAddressOf()));
            }
            return false;
        }

        /** @brief 按缩放方向与源色度返回后处理锐化强度和反振铃余量（均为实测最优值）。 */
        auto SelectPostSharpen(SurfaceMode Mode, bool IsUpscale, bool IsDownscale, bool IsRgb) noexcept
            -> std::pair<float, float>
        {
            if (Mode == SurfaceMode::Desktop)
            {
                if (IsUpscale)
                {
                    return {0.72f, 0.05f};
                }
                if (IsDownscale)
                {
                    return {0.65f, 0.05f};
                }
                return IsRgb ? std::pair{0.0f, 0.0f} : std::pair{0.38f, 0.03f};
            }
            if (IsUpscale)
            {
                return {0.45f, 0.03f};
            }
            if (IsDownscale)
            {
                return {0.40f, 0.03f};
            }
            return IsRgb ? std::pair{0.0f, 0.0f} : std::pair{0.25f, 0.02f};
        }
    } // namespace

    auto DxgiSurface::ReleaseCudaY444() noexcept -> void
    {
        const auto& Api = LoadGstCudaApi();
        if (Y444CudaCtx_ && Api.Ready())
        {
            if (Api.ContextPush(Y444CudaCtx_))
            {
                for (auto& Res : Y444CudaRes_)
                {
                    if (Res)
                    {
                        (void)Api.Unregister(Res);
                        Res = nullptr;
                    }
                }
                (void)Api.ContextPop(nullptr);
            }
        }
        Y444CudaRes_ = {};
        if (Y444CudaCtx_)
        {
            gst_object_unref(Y444CudaCtx_);
            Y444CudaCtx_ = nullptr;
        }
        for (auto& Srv : Y444Srv_)
        {
            Srv.Reset();
        }
        for (auto& Tex : Y444Tex_)
        {
            Tex.Reset();
        }
        Y444W_ = 0;
        Y444H_ = 0;
    }

    auto DxgiSurface::Reset() noexcept -> void
    {
        const bool HadSwapChain = SwapChain_ != nullptr;
        ReleaseCudaY444();
        MoveScratch_.Reset();
        CanvasSrv_.Reset();
        CanvasRtv_.Reset();
        Canvas_.Reset();
        HasRegions_ = false;
        StageSrv_.Reset();
        StageRtv_.Reset();
        StageTex_.Reset();
        StageW_ = 0;
        StageH_ = 0;
        SourceRgbSrv_.Reset();
        SourceRgbRtv_.Reset();
        SourceRgbTex_.Reset();
        SourceRgbW_ = 0;
        SourceRgbH_ = 0;
        ShaderCopySrv1_.Reset();
        ShaderCopySrv0_.Reset();
        ShaderCopyTex_.Reset();
        ShaderCopyW_ = 0;
        ShaderCopyH_ = 0;
        ShaderCopyFmt_ = DXGI_FORMAT_UNKNOWN;
        LinearSampler_.Reset();
        ParamsBuffer_.Reset();
        PostSharpenShader_.Reset();
        FsrEasuShader_.Reset();
        Lanczos2ArShader_.Reset();
        Y444ToRgbShader_.Reset();
        Nv12BilateralSharpenShader_.Reset();
        Nv12BilateralShader_.Reset();
        CopyShader_.Reset();
        VertexShader_.Reset();
        ShadersAttempted_ = false;
        ShadersReady_ = false;
        BackbufferRtv_.Reset();
        FallbackInputTex_.Reset();
        FallbackFmt_ = DXGI_FORMAT_UNKNOWN;
        OutputView_.Reset();
        Processor_.Reset();
        Enumerator_.Reset();
        if (FrameLatencyWaitable_)
        {
            CloseHandle(FrameLatencyWaitable_);
            FrameLatencyWaitable_ = nullptr;
        }
        SwapChain_.Reset();
        if (HadSwapChain && Context_ && GstDevice_)
        {
            // Flip-Discard 交换链在释放后需立刻 Flush 排空延迟销毁队列，防止重连换设备时绑定同一 HWND 失败。
            D3d11DeviceLock Guard(GstDevice_);
            Context_->Flush();
        }
        VideoContext_.Reset();
        VideoDevice_.Reset();
        Context_.Reset();
        Device_.Reset();
        if (GstDevice_)
        {
            gst_object_unref(GstDevice_);
            GstDevice_ = nullptr;
        }
        SwapW_ = 0;
        SwapH_ = 0;
        SrcW_ = 0;
        SrcH_ = 0;
        VpOutW_ = 0;
        VpOutH_ = 0;
        SwapFlags_ = 0;
        TearingSupported_ = false;
    }

    auto DxgiSurface::CopyCanvas() const -> std::shared_ptr<const VideoStill>
    {
        if (!Canvas_ || !GstDevice_ || !HasRegions_) return {};
        D3d11DeviceLock Guard(GstDevice_);
        D3D11_TEXTURE2D_DESC Desc{};
        Canvas_->GetDesc(&Desc);
        Desc.Usage = D3D11_USAGE_STAGING;
        Desc.BindFlags = 0;
        Desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> Staging;
        if (FAILED(Device_->CreateTexture2D(&Desc, nullptr, &Staging))) return {};
        auto Result = std::make_shared<VideoStill>();
        Result->Width = CanvasWidth_;
        Result->Height = CanvasHeight_;
        const auto Pitch = std::size_t{CanvasWidth_} * 4;
        Result->Pixels.resize(Pitch * CanvasHeight_);
        Context_->CopyResource(Staging.Get(), Canvas_.Get());
        D3D11_MAPPED_SUBRESOURCE Memory{};
        if (FAILED(Context_->Map(Staging.Get(), 0, D3D11_MAP_READ, 0, &Memory))) return {};
        for (std::size_t I = 0; I < CanvasHeight_; ++I)
            std::memcpy(Result->Pixels.data() + I * Pitch,
                static_cast<const BYTE*>(Memory.pData) + I * Memory.RowPitch, Pitch);
        Context_->Unmap(Staging.Get(), 0);
        return Result;
    }

    auto DxgiSurface::EnsureOutputView() noexcept -> bool
    {
        if (!SwapChain_ || !VideoDevice_ || !Enumerator_)
        {
            return false;
        }
        if (OutputView_)
        {
            return true;
        }
        ComPtr<ID3D11Texture2D> BackBuffer;
        if (FAILED(SwapChain_->GetBuffer(0, IID_PPV_ARGS(BackBuffer.GetAddressOf()))))
        {
            return false;
        }
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC OutDesc{};
        OutDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        OutDesc.Texture2D.MipSlice = 0;
        return SUCCEEDED(VideoDevice_->CreateVideoProcessorOutputView(BackBuffer.Get(), Enumerator_.Get(),
            &OutDesc, OutputView_.ReleaseAndGetAddressOf()));
    }

    auto DxgiSurface::EnsureBackbufferRtv() noexcept -> bool
    {
        if (!SwapChain_ || !Device_)
        {
            return false;
        }
        if (BackbufferRtv_)
        {
            return true;
        }
        ComPtr<ID3D11Texture2D> BackBuffer;
        if (FAILED(SwapChain_->GetBuffer(0, IID_PPV_ARGS(BackBuffer.GetAddressOf()))))
        {
            return false;
        }
        return SUCCEEDED(Device_->CreateRenderTargetView(
            BackBuffer.Get(), nullptr, BackbufferRtv_.ReleaseAndGetAddressOf()));
    }

    auto DxgiSurface::EnsureShaders() noexcept -> bool
    {
        if (ShadersReady_)
        {
            return true;
        }
        if (ShadersAttempted_ || !Device_)
        {
            return false;
        }
        ShadersAttempted_ = true;
        std::string Source;
        try
        {
            Source.reserve(sizeof(PresentShaderPart1) + sizeof(PresentShaderPart2));
            Source.append(PresentShaderPart1, sizeof(PresentShaderPart1) - 1);
            Source.append(PresentShaderPart2, sizeof(PresentShaderPart2) - 1);
        }
        catch (...)
        {
            return false;
        }

        const auto VsBlob = CompileShaderBlob(Source, "vs_main", "vs_5_0");
        const auto CopyBlob = CompileShaderBlob(Source, "ps_copy_1to1", "ps_5_0");
        const auto Nv12Blob = CompileShaderBlob(Source, "ps_nv12_bilateral", "ps_5_0");
        const auto Nv12SharpBlob = CompileShaderBlob(Source, "ps_nv12_bilateral_sharpen", "ps_5_0");
        const auto Y444Blob = CompileShaderBlob(Source, "ps_y444_to_rgb", "ps_5_0");
        const auto LanczosBlob = CompileShaderBlob(Source, "ps_lanczos2_ar", "ps_5_0");
        const auto FsrBlob = CompileShaderBlob(Source, "ps_fsr_easu", "ps_5_0");
        const auto SharpenBlob = CompileShaderBlob(Source, "ps_post_sharpen", "ps_5_0");
        if (!VsBlob || !CopyBlob || !Nv12Blob || !Nv12SharpBlob || !Y444Blob ||
            !LanczosBlob || !FsrBlob || !SharpenBlob)
        {
            return false;
        }
        if (FAILED(Device_->CreateVertexShader(VsBlob->GetBufferPointer(), VsBlob->GetBufferSize(),
                nullptr, VertexShader_.ReleaseAndGetAddressOf())) ||
            FAILED(Device_->CreatePixelShader(CopyBlob->GetBufferPointer(), CopyBlob->GetBufferSize(),
                nullptr, CopyShader_.ReleaseAndGetAddressOf())) ||
            FAILED(Device_->CreatePixelShader(Nv12Blob->GetBufferPointer(), Nv12Blob->GetBufferSize(),
                nullptr, Nv12BilateralShader_.ReleaseAndGetAddressOf())) ||
            FAILED(Device_->CreatePixelShader(Nv12SharpBlob->GetBufferPointer(), Nv12SharpBlob->GetBufferSize(),
                nullptr, Nv12BilateralSharpenShader_.ReleaseAndGetAddressOf())) ||
            FAILED(Device_->CreatePixelShader(Y444Blob->GetBufferPointer(), Y444Blob->GetBufferSize(),
                nullptr, Y444ToRgbShader_.ReleaseAndGetAddressOf())) ||
            FAILED(Device_->CreatePixelShader(LanczosBlob->GetBufferPointer(), LanczosBlob->GetBufferSize(),
                nullptr, Lanczos2ArShader_.ReleaseAndGetAddressOf())) ||
            FAILED(Device_->CreatePixelShader(FsrBlob->GetBufferPointer(), FsrBlob->GetBufferSize(),
                nullptr, FsrEasuShader_.ReleaseAndGetAddressOf())) ||
            FAILED(Device_->CreatePixelShader(SharpenBlob->GetBufferPointer(), SharpenBlob->GetBufferSize(),
                nullptr, PostSharpenShader_.ReleaseAndGetAddressOf())))
        {
            return false;
        }
        D3D11_SAMPLER_DESC SampDesc{};
        SampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        SampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        SampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        SampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        SampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        SampDesc.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(Device_->CreateSamplerState(&SampDesc, LinearSampler_.ReleaseAndGetAddressOf())))
        {
            return false;
        }
        D3D11_BUFFER_DESC CbDesc{};
        CbDesc.ByteWidth = sizeof(ShaderParams);
        CbDesc.Usage = D3D11_USAGE_DEFAULT;
        CbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(Device_->CreateBuffer(&CbDesc, nullptr, ParamsBuffer_.ReleaseAndGetAddressOf())))
        {
            return false;
        }
        ShadersReady_ = true;
        return true;
    }

    auto DxgiSurface::EnsureIntermediateTex(UINT Width, UINT Height,
        ComPtr<ID3D11Texture2D>& Tex, ComPtr<ID3D11RenderTargetView>& Rtv,
        ComPtr<ID3D11ShaderResourceView>& Srv, UINT& CachedW, UINT& CachedH) noexcept -> bool
    {
        if (!Device_ || !Width || !Height)
        {
            return false;
        }
        if (Tex && Rtv && Srv && CachedW == Width && CachedH == Height)
        {
            return true;
        }
        Srv.Reset();
        Rtv.Reset();
        Tex.Reset();
        CachedW = 0;
        CachedH = 0;
        D3D11_TEXTURE2D_DESC Desc{};
        Desc.Width = Width;
        Desc.Height = Height;
        Desc.MipLevels = 1;
        Desc.ArraySize = 1;
        Desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        Desc.SampleDesc = {1, 0};
        Desc.Usage = D3D11_USAGE_DEFAULT;
        Desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11ShaderResourceView> Unused;
        if (FAILED(Device_->CreateTexture2D(&Desc, nullptr, Tex.ReleaseAndGetAddressOf())) ||
            FAILED(Device_->CreateRenderTargetView(Tex.Get(), nullptr, Rtv.ReleaseAndGetAddressOf())) ||
            !CreateSliceSrvs(Device_.Get(), Tex.Get(), DXGI_FORMAT_B8G8R8A8_UNORM, 0, Srv, Unused))
        {
            Srv.Reset();
            Rtv.Reset();
            Tex.Reset();
            return false;
        }
        CachedW = Width;
        CachedH = Height;
        return true;
    }

    auto DxgiSurface::DrawShaderPass(ID3D11PixelShader* Shader, ID3D11ShaderResourceView* Srv0,
        ID3D11ShaderResourceView* Srv1, ID3D11ShaderResourceView* Srv2,
        ID3D11RenderTargetView* TargetRtv, const RECT& ViewportRect,
        const ShaderParams& Params) noexcept -> void
    {
        Context_->UpdateSubresource(ParamsBuffer_.Get(), 0, nullptr, &Params, 0, 0);
        D3D11_VIEWPORT Viewport{
            static_cast<float>(ViewportRect.left),
            static_cast<float>(ViewportRect.top),
            static_cast<float>(std::max<LONG>(1, ViewportRect.right - ViewportRect.left)),
            static_cast<float>(std::max<LONG>(1, ViewportRect.bottom - ViewportRect.top)),
            0.0f,
            1.0f,
        };
        Context_->RSSetViewports(1, &Viewport);
        Context_->RSSetState(nullptr);
        Context_->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
        Context_->OMSetDepthStencilState(nullptr, 0);
        Context_->IASetInputLayout(nullptr);
        Context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        Context_->VSSetShader(VertexShader_.Get(), nullptr, 0);
        Context_->HSSetShader(nullptr, nullptr, 0);
        Context_->DSSetShader(nullptr, nullptr, 0);
        Context_->GSSetShader(nullptr, nullptr, 0);
        Context_->PSSetShader(Shader, nullptr, 0);

        ID3D11Buffer* Cb = ParamsBuffer_.Get();
        ID3D11ShaderResourceView* Srvs[3] = {Srv0, Srv1, Srv2};
        ID3D11SamplerState* Sampler = LinearSampler_.Get();
        Context_->VSSetConstantBuffers(0, 1, &Cb);
        Context_->PSSetConstantBuffers(0, 1, &Cb);
        Context_->PSSetSamplers(0, 1, &Sampler);
        Context_->PSSetShaderResources(0, 3, Srvs);
        Context_->OMSetRenderTargets(1, &TargetRtv, nullptr);
        Context_->Draw(3, 0);

        // 清理着色器绑定槽，避免下一 Pass 或同设备 GStreamer 管线触发资源读写冒险。
        ID3D11ShaderResourceView* NullSrvs[3] = {nullptr, nullptr, nullptr};
        ID3D11RenderTargetView* NullRtv = nullptr;
        Context_->PSSetShaderResources(0, 3, NullSrvs);
        Context_->OMSetRenderTargets(1, &NullRtv, nullptr);
    }

    auto ComputePresentRects(SurfaceMode Mode, int ClientW, int ClientH,
        int SrcW, int SrcH, bool ZoomOneToOne) noexcept -> PresentRects
    {
        if (ClientW <= 0 || ClientH <= 0 || SrcW <= 0 || SrcH <= 0)
        {
            return {};
        }
        if (Mode == SurfaceMode::Desktop && ZoomOneToOne)
        {
            int FullX = (ClientW - SrcW) / 2;
            int FullY = (ClientH - SrcH) / 2;
            if (SrcW > ClientW)
            {
                const int MaxPanX = SrcW - ClientW;
                FullX = -((MaxPanX * 32767) / 65535);
            }
            if (SrcH > ClientH)
            {
                const int MaxPanY = SrcH - ClientH;
                FullY = -((MaxPanY * 32767) / 65535);
            }
            const int SrcOriginX = std::max(0, -FullX);
            const int SrcOriginY = std::max(0, -FullY);
            const int DstLeft = std::max(0, FullX);
            const int DstTop = std::max(0, FullY);
            const int VisibleW = std::max(1, std::min(ClientW - DstLeft, SrcW - SrcOriginX));
            const int VisibleH = std::max(1, std::min(ClientH - DstTop, SrcH - SrcOriginY));
            return {
                {SrcOriginX, SrcOriginY, SrcOriginX + VisibleW, SrcOriginY + VisibleH},
                {DstLeft, DstTop, DstLeft + VisibleW, DstTop + VisibleH},
            };
        }
        return {
            {0, 0, SrcW, SrcH},
            Destination(Mode, ClientW, ClientH, SrcW, SrcH),
        };
    }

    auto DxgiSurface::RenderY444WithShader(ID3D11ShaderResourceView* SrvY, ID3D11ShaderResourceView* SrvU,
        ID3D11ShaderResourceView* SrvV, UINT SrcW, UINT SrcH, ID3D11RenderTargetView* TargetRtv,
        UINT TargetW, UINT TargetH, const RECT& DstRect, UINT InfoW, UINT InfoH,
        bool IsFullRange, bool IsBt601, bool AllowSharpen, bool ClearLetterbox,
        UINT OriginX, UINT OriginY) noexcept -> bool
    {
        if (!EnsureShaders() || !TargetRtv || !SrvY || !SrvU || !SrvV)
        {
            return false;
        }
        const UINT SafeOriginX = std::min(OriginX, SrcW > 0 ? SrcW - 1 : 0u);
        const UINT SafeOriginY = std::min(OriginY, SrcH > 0 ? SrcH - 1 : 0u);
        const UINT ValidW = std::clamp(InfoW, 1u, std::max(1u, SrcW - SafeOriginX));
        const UINT ValidH = std::clamp(InfoH, 1u, std::max(1u, SrcH - SafeOriginY));
        const UINT DstW = static_cast<UINT>(std::max<LONG>(1, DstRect.right - DstRect.left));
        const UINT DstH = static_cast<UINT>(std::max<LONG>(1, DstRect.bottom - DstRect.top));

        const bool IsScaled = DstW != ValidW || DstH != ValidH;
        const bool IsUpscale = DstW > ValidW && DstH > ValidH;
        const bool IsDownscale = IsScaled && !IsUpscale;
        const auto [Sharpness, Overshoot] = AllowSharpen
            ? SelectPostSharpen(Mode_, IsUpscale, IsDownscale, true)
            : std::pair{0.0f, 0.0f};
        const bool NeedSharpen = Sharpness > 0.001f;

        if (ClearLetterbox && (DstRect.left > 0 || DstRect.top > 0 ||
                static_cast<UINT>(DstRect.right) < TargetW ||
                static_cast<UINT>(DstRect.bottom) < TargetH))
        {
            constexpr float Black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
            Context_->ClearRenderTargetView(TargetRtv, Black);
        }

        ShaderParams YuvParams{};
        YuvParams.SrcW = static_cast<float>(SrcW);
        YuvParams.SrcH = static_cast<float>(SrcH);
        YuvParams.InvSrcW = 1.0f / std::max(1.0f, YuvParams.SrcW);
        YuvParams.InvSrcH = 1.0f / std::max(1.0f, YuvParams.SrcH);
        YuvParams.ValidW = static_cast<float>(ValidW);
        YuvParams.ValidH = static_cast<float>(ValidH);
        YuvParams.DstW = static_cast<float>(ValidW);
        YuvParams.DstH = static_cast<float>(ValidH);
        YuvParams.IsFullRange = IsFullRange ? 1.0f : 0.0f;
        YuvParams.IsBt601 = IsBt601 ? 1.0f : 0.0f;
        YuvParams.SrcOriginX = static_cast<float>(SafeOriginX);
        YuvParams.SrcOriginY = static_cast<float>(SafeOriginY);

        // 1:1 真彩 4:4:4 一步直写目标 RTV，彻底省去 d3d11convert 与中间 RGB 缓冲。
        if (!IsScaled && !NeedSharpen)
        {
            DrawShaderPass(Y444ToRgbShader_.Get(), SrvY, SrvU, SrvV, TargetRtv, DstRect, YuvParams);
            return true;
        }
        if (!EnsureIntermediateTex(ValidW, ValidH, SourceRgbTex_, SourceRgbRtv_, SourceRgbSrv_,
                SourceRgbW_, SourceRgbH_))
        {
            return false;
        }
        const RECT FullSrc{0, 0, static_cast<LONG>(ValidW), static_cast<LONG>(ValidH)};
        DrawShaderPass(Y444ToRgbShader_.Get(), SrvY, SrvU, SrvV, SourceRgbRtv_.Get(), FullSrc, YuvParams);

        if (!IsScaled)
        {
            ShaderParams PassParams{};
            PassParams.SrcW = static_cast<float>(ValidW);
            PassParams.SrcH = static_cast<float>(ValidH);
            PassParams.InvSrcW = 1.0f / static_cast<float>(ValidW);
            PassParams.InvSrcH = 1.0f / static_cast<float>(ValidH);
            PassParams.ValidW = static_cast<float>(ValidW);
            PassParams.ValidH = static_cast<float>(ValidH);
            PassParams.DstW = static_cast<float>(DstW);
            PassParams.DstH = static_cast<float>(DstH);
            PassParams.Param0 = Sharpness;
            PassParams.Param1 = Overshoot;
            DrawShaderPass(PostSharpenShader_.Get(), SourceRgbSrv_.Get(), nullptr, nullptr,
                TargetRtv, DstRect, PassParams);
            return true;
        }

        ShaderParams ScaleParams{};
        ScaleParams.SrcW = static_cast<float>(ValidW);
        ScaleParams.SrcH = static_cast<float>(ValidH);
        ScaleParams.InvSrcW = 1.0f / static_cast<float>(ValidW);
        ScaleParams.InvSrcH = 1.0f / static_cast<float>(ValidH);
        ScaleParams.ValidW = static_cast<float>(ValidW);
        ScaleParams.ValidH = static_cast<float>(ValidH);
        ScaleParams.DstW = static_cast<float>(DstW);
        ScaleParams.DstH = static_cast<float>(DstH);
        ScaleParams.Param0 = 0.85f;
        auto* ScaleShader = IsUpscale ? FsrEasuShader_.Get() : Lanczos2ArShader_.Get();

        if (!NeedSharpen)
        {
            DrawShaderPass(ScaleShader, SourceRgbSrv_.Get(), nullptr, nullptr, TargetRtv, DstRect, ScaleParams);
            return true;
        }
        if (!EnsureIntermediateTex(DstW, DstH, StageTex_, StageRtv_, StageSrv_, StageW_, StageH_))
        {
            DrawShaderPass(ScaleShader, SourceRgbSrv_.Get(), nullptr, nullptr, TargetRtv, DstRect, ScaleParams);
            return true;
        }
        const RECT StageRect{0, 0, static_cast<LONG>(DstW), static_cast<LONG>(DstH)};
        DrawShaderPass(ScaleShader, SourceRgbSrv_.Get(), nullptr, nullptr, StageRtv_.Get(), StageRect, ScaleParams);

        ShaderParams SharpenParams{};
        SharpenParams.SrcW = static_cast<float>(DstW);
        SharpenParams.SrcH = static_cast<float>(DstH);
        SharpenParams.InvSrcW = 1.0f / static_cast<float>(DstW);
        SharpenParams.InvSrcH = 1.0f / static_cast<float>(DstH);
        SharpenParams.ValidW = static_cast<float>(DstW);
        SharpenParams.ValidH = static_cast<float>(DstH);
        SharpenParams.DstW = static_cast<float>(DstW);
        SharpenParams.DstH = static_cast<float>(DstH);
        SharpenParams.Param0 = Sharpness;
        SharpenParams.Param1 = Overshoot;
        DrawShaderPass(PostSharpenShader_.Get(), StageSrv_.Get(), nullptr, nullptr, TargetRtv, DstRect, SharpenParams);
        return true;
    }

    auto DxgiSurface::UploadCudaY444(GstBuffer* Buf, const GstVideoInfo& Info, UINT ClientW, UINT ClientH) noexcept
        -> bool
    {
        const auto& Api = LoadGstCudaApi();
        if (!Api.Ready() || !Buf || Info.width <= 0 || Info.height <= 0)
        {
            return false;
        }
        GstMemory* Mem = gst_buffer_peek_memory(Buf, 0);
        if (!Mem || !Api.IsCudaMemory(Mem))
        {
            return false;
        }
        auto* CudaMem = reinterpret_cast<GstCudaMemoryLayout*>(Mem);
        void* CudaCtx = CudaMem->Context;
        if (!CudaCtx)
        {
            return false;
        }

        const UINT W = static_cast<UINT>(Info.width);
        const UINT H = static_cast<UINT>(Info.height);
        if (!GstDevice_)
        {
            guint DevId = 0;
            g_object_get(G_OBJECT(CudaCtx), "cuda-device-id", &DevId, nullptr);
            const gint64 Luid = Api.FindLuid ? Api.FindLuid(static_cast<int>(DevId)) : 0;
            GstD3D11Device* Created = Luid
                ? gst_d3d11_device_new_for_adapter_luid(Luid, D3D11_CREATE_DEVICE_BGRA_SUPPORT)
                : gst_d3d11_device_new(0, D3D11_CREATE_DEVICE_BGRA_SUPPORT);
            if (!Created)
            {
                return false;
            }
            const bool Ready = [&]() noexcept
            {
                D3d11DeviceLock Lock(Created);
                return Prepare(Created, ClientW, ClientH, W, H);
            }();
            gst_object_unref(Created);
            if (!Ready)
            {
                return false;
            }
        }
        else
        {
            D3d11DeviceLock Lock(GstDevice_);
            if (!Prepare(GstDevice_, ClientW, ClientH, W, H))
            {
                return false;
            }
        }

        if (Y444W_ != W || Y444H_ != H || Y444CudaCtx_ != CudaCtx || !Y444CudaRes_[0])
        {
            D3d11DeviceLock Lock(GstDevice_);
            ReleaseCudaY444();
            D3D11_TEXTURE2D_DESC Desc{};
            Desc.Width = W;
            Desc.Height = H;
            Desc.MipLevels = 1;
            Desc.ArraySize = 1;
            Desc.Format = DXGI_FORMAT_R8_UNORM;
            Desc.SampleDesc = {1, 0};
            Desc.Usage = D3D11_USAGE_DEFAULT;
            Desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            for (std::size_t P = 0; P < 3; ++P)
            {
                if (FAILED(Device_->CreateTexture2D(&Desc, nullptr, Y444Tex_[P].ReleaseAndGetAddressOf())) ||
                    !CreateR8PlaneSrv(Device_.Get(), Y444Tex_[P].Get(), 0, Y444Srv_[P]))
                {
                    ReleaseCudaY444();
                    return false;
                }
            }
            if (!Api.ContextPush(CudaCtx))
            {
                ReleaseCudaY444();
                return false;
            }
            bool RegOk = true;
            for (std::size_t P = 0; P < 3; ++P)
            {
                if (Api.RegisterD3D11(&Y444CudaRes_[P], Y444Tex_[P].Get(), 0u) != 0)
                {
                    RegOk = false;
                    break;
                }
                if (Api.SetMapFlags)
                {
                    (void)Api.SetMapFlags(Y444CudaRes_[P], 2u); // CU_GRAPHICS_MAP_RESOURCE_FLAGS_WRITE_DISCARD
                }
            }
            (void)Api.ContextPop(nullptr);
            if (!RegOk)
            {
                Y444CudaCtx_ = gst_object_ref(CudaCtx);
                ReleaseCudaY444();
                return false;
            }
            Y444CudaCtx_ = gst_object_ref(CudaCtx);
            Y444W_ = W;
            Y444H_ = H;
        }

        GstVideoInfo MutableInfo = Info;
        GstVideoFrame Frame{};
        constexpr auto MapReadCuda = static_cast<GstMapFlags>(GST_MAP_READ | (GST_MAP_FLAG_LAST << 1));
        if (!gst_video_frame_map(&Frame, &MutableInfo, Buf, MapReadCuda))
        {
            return false;
        }

        bool Copied = false;
        if (Api.ContextPush(CudaCtx))
        {
            void* StreamObj = Api.GetStream ? Api.GetStream(Mem) : nullptr;
            void* CuStream = (StreamObj && Api.StreamHandle) ? Api.StreamHandle(StreamObj) : nullptr;
            if (Api.Map(3u, Y444CudaRes_.data(), CuStream) == 0)
            {
                Copied = true;
                for (std::size_t P = 0; P < 3; ++P)
                {
                    void* DstArr = nullptr;
                    if (Api.GetMappedArray(&DstArr, Y444CudaRes_[P], 0u, 0u) != 0 || !DstArr)
                    {
                        Copied = false;
                        break;
                    }
                    CudaMemcpy2dDesc Copy{};
                    Copy.SrcMemoryType = 2; // CU_MEMORYTYPE_DEVICE
                    Copy.SrcDevice = reinterpret_cast<std::uintptr_t>(GST_VIDEO_FRAME_PLANE_DATA(&Frame, P));
                    Copy.SrcPitch = static_cast<std::size_t>(GST_VIDEO_FRAME_PLANE_STRIDE(&Frame, P));
                    Copy.DstMemoryType = 3; // CU_MEMORYTYPE_ARRAY
                    Copy.DstArray = DstArr;
                    Copy.WidthInBytes = W;
                    Copy.Height = H;
                    if (Api.Memcpy2DAsync(&Copy, CuStream) != 0)
                    {
                        Copied = false;
                        break;
                    }
                }
                (void)Api.Unmap(3u, Y444CudaRes_.data(), CuStream);
                if (Copied)
                {
                    (void)Api.StreamSync(CuStream);
                }
            }
            (void)Api.ContextPop(nullptr);
        }
        gst_video_frame_unmap(&Frame);
        return Copied;
    }

    auto DxgiSurface::RenderWithShader(ID3D11Texture2D* SrcTex, const D3D11_TEXTURE2D_DESC& SrcDesc,
        UINT SubIdx, ID3D11RenderTargetView* TargetRtv, UINT TargetW, UINT TargetH, const RECT& DstRect,
        UINT InfoW, UINT InfoH, bool IsFullRange, bool IsBt601, bool AllowSharpen,
        bool ClearLetterbox, UINT OriginX, UINT OriginY) noexcept -> bool
    {
        if (!EnsureShaders() || !TargetRtv || !SrcTex || !IsShaderSupportedFormat(SrcDesc.Format))
        {
            return false;
        }
        const bool IsRgb = IsRgbFormat(SrcDesc.Format);
        ComPtr<ID3D11ShaderResourceView> LocalSrv0;
        ComPtr<ID3D11ShaderResourceView> LocalSrv1;
        ID3D11ShaderResourceView* Srv0 = nullptr;
        ID3D11ShaderResourceView* Srv1 = nullptr;

        if (SrcTex == Canvas_.Get() && CanvasSrv_)
        {
            Srv0 = CanvasSrv_.Get();
        }
        else if ((SrcDesc.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0 &&
            CreateSliceSrvs(Device_.Get(), SrcTex, SrcDesc.Format, SubIdx, LocalSrv0, LocalSrv1))
        {
            Srv0 = LocalSrv0.Get();
            Srv1 = LocalSrv1.Get();
        }
        else
        {
            // 若解码器纹理未声明 BIND_SHADER_RESOURCE，则在 VRAM 内零 CPU 拷贝到常驻 SRV 纹理。
            if (!ShaderCopyTex_ || ShaderCopyW_ != SrcDesc.Width || ShaderCopyH_ != SrcDesc.Height ||
                ShaderCopyFmt_ != SrcDesc.Format)
            {
                ShaderCopySrv1_.Reset();
                ShaderCopySrv0_.Reset();
                ShaderCopyTex_.Reset();
                D3D11_TEXTURE2D_DESC CopyDesc{};
                CopyDesc.Width = SrcDesc.Width;
                CopyDesc.Height = SrcDesc.Height;
                CopyDesc.MipLevels = 1;
                CopyDesc.ArraySize = 1;
                CopyDesc.Format = SrcDesc.Format;
                CopyDesc.SampleDesc = {1, 0};
                CopyDesc.Usage = D3D11_USAGE_DEFAULT;
                CopyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                if (FAILED(Device_->CreateTexture2D(
                        &CopyDesc, nullptr, ShaderCopyTex_.ReleaseAndGetAddressOf())) ||
                    !CreateSliceSrvs(Device_.Get(), ShaderCopyTex_.Get(), SrcDesc.Format, 0,
                        ShaderCopySrv0_, ShaderCopySrv1_))
                {
                    ShaderCopyTex_.Reset();
                    return false;
                }
                ShaderCopyW_ = SrcDesc.Width;
                ShaderCopyH_ = SrcDesc.Height;
                ShaderCopyFmt_ = SrcDesc.Format;
            }
            Context_->CopySubresourceRegion(
                ShaderCopyTex_.Get(), 0, 0, 0, 0, SrcTex, SubIdx, nullptr);
            Srv0 = ShaderCopySrv0_.Get();
            Srv1 = ShaderCopySrv1_.Get();
        }

        const UINT SafeOriginX = std::min(OriginX, SrcDesc.Width > 0 ? SrcDesc.Width - 1 : 0u);
        const UINT SafeOriginY = std::min(OriginY, SrcDesc.Height > 0 ? SrcDesc.Height - 1 : 0u);
        const UINT ValidW = std::clamp(InfoW, 1u, std::max(1u, SrcDesc.Width - SafeOriginX));
        const UINT ValidH = std::clamp(InfoH, 1u, std::max(1u, SrcDesc.Height - SafeOriginY));
        const UINT DstW = static_cast<UINT>(std::max<LONG>(1, DstRect.right - DstRect.left));
        const UINT DstH = static_cast<UINT>(std::max<LONG>(1, DstRect.bottom - DstRect.top));

        const bool IsScaled = DstW != ValidW || DstH != ValidH;
        const bool IsUpscale = DstW > ValidW && DstH > ValidH;
        const bool IsDownscale = IsScaled && !IsUpscale;
        const auto [Sharpness, Overshoot] = AllowSharpen
            ? SelectPostSharpen(Mode_, IsUpscale, IsDownscale, IsRgb)
            : std::pair{0.0f, 0.0f};
        const bool NeedSharpen = Sharpness > 0.001f;

        if (ClearLetterbox && (DstRect.left > 0 || DstRect.top > 0 ||
                static_cast<UINT>(DstRect.right) < TargetW ||
                static_cast<UINT>(DstRect.bottom) < TargetH))
        {
            constexpr float Black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
            Context_->ClearRenderTargetView(TargetRtv, Black);
        }

        // Stage 0: NV12/P010 通过亮度引导联合双边上采样转为干净的 RGB 源纹理。
        // 若无需缩放且无需锐化（例如初始化 Canvas_），则一步直写目标 RTV，省去中间缓冲。
        ID3D11ShaderResourceView* RgbSrv = Srv0;
        UINT RgbTexW = SrcDesc.Width;
        UINT RgbTexH = SrcDesc.Height;
        if (!IsRgb)
        {
            ShaderParams YuvParams{};
            YuvParams.SrcW = static_cast<float>(SrcDesc.Width);
            YuvParams.SrcH = static_cast<float>(SrcDesc.Height);
            YuvParams.InvSrcW = 1.0f / std::max(1.0f, YuvParams.SrcW);
            YuvParams.InvSrcH = 1.0f / std::max(1.0f, YuvParams.SrcH);
            YuvParams.ValidW = static_cast<float>(ValidW);
            YuvParams.ValidH = static_cast<float>(ValidH);
            YuvParams.DstW = static_cast<float>(ValidW);
            YuvParams.DstH = static_cast<float>(ValidH);
            YuvParams.Param0 = 0.22f; // 实测在 d3d11convert/d3d11h265dec NV12 上最优的联合双边亮度 sigma。
            YuvParams.IsFullRange = IsFullRange ? 1.0f : 0.0f;
            YuvParams.IsBt601 = IsBt601 ? 1.0f : 0.0f;
            YuvParams.SrcOriginX = static_cast<float>(SafeOriginX);
            YuvParams.SrcOriginY = static_cast<float>(SafeOriginY);

            if (!IsScaled)
            {
                if (NeedSharpen)
                {
                    // 1:1 NV12 单 Pass 融合：直接把双边上采样与 Y 平面锐化合并出图，省去整张 4K 中间纹理。
                    YuvParams.Param1 = Sharpness;
                    YuvParams.Param2 = Overshoot;
                    DrawShaderPass(Nv12BilateralSharpenShader_.Get(), Srv0, Srv1, nullptr, TargetRtv,
                        DstRect, YuvParams);
                }
                else
                {
                    DrawShaderPass(Nv12BilateralShader_.Get(), Srv0, Srv1, nullptr, TargetRtv,
                        DstRect, YuvParams);
                }
                return true;
            }
            if (!EnsureIntermediateTex(ValidW, ValidH, SourceRgbTex_, SourceRgbRtv_, SourceRgbSrv_,
                    SourceRgbW_, SourceRgbH_))
            {
                return false;
            }
            const RECT FullSrc{0, 0, static_cast<LONG>(ValidW), static_cast<LONG>(ValidH)};
            DrawShaderPass(Nv12BilateralShader_.Get(), Srv0, Srv1, nullptr, SourceRgbRtv_.Get(), FullSrc, YuvParams);
            RgbSrv = SourceRgbSrv_.Get();
            RgbTexW = ValidW;
            RgbTexH = ValidH;
        }

        // Case A: 1:1 原生分辨率呈现（无锐化且满屏 BGRA 走 CopySubresourceRegion 0% 3D 引擎直拷）。
        if (!IsScaled)
        {
            if (IsRgb && !NeedSharpen && SrcDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM &&
                TargetRtv == BackbufferRtv_.Get() && DstRect.left == 0 && DstRect.top == 0 &&
                static_cast<UINT>(DstRect.right) == TargetW && static_cast<UINT>(DstRect.bottom) == TargetH &&
                SwapChain_)
            {
                ComPtr<ID3D11Texture2D> BackBuffer;
                if (SUCCEEDED(SwapChain_->GetBuffer(0, IID_PPV_ARGS(BackBuffer.GetAddressOf()))))
                {
                    const D3D11_BOX Box{SafeOriginX, SafeOriginY, 0, SafeOriginX + ValidW, SafeOriginY + ValidH, 1};
                    Context_->CopySubresourceRegion(BackBuffer.Get(), 0, 0, 0, 0, SrcTex, SubIdx, &Box);
                    return true;
                }
            }
            ShaderParams PassParams{};
            PassParams.SrcW = static_cast<float>(RgbTexW);
            PassParams.SrcH = static_cast<float>(RgbTexH);
            PassParams.InvSrcW = 1.0f / std::max(1.0f, PassParams.SrcW);
            PassParams.InvSrcH = 1.0f / std::max(1.0f, PassParams.SrcH);
            PassParams.ValidW = static_cast<float>(ValidW);
            PassParams.ValidH = static_cast<float>(ValidH);
            PassParams.DstW = static_cast<float>(DstW);
            PassParams.DstH = static_cast<float>(DstH);
            PassParams.Param0 = Sharpness;
            PassParams.Param1 = Overshoot;
            PassParams.SrcOriginX = IsRgb ? static_cast<float>(SafeOriginX) : 0.0f;
            PassParams.SrcOriginY = IsRgb ? static_cast<float>(SafeOriginY) : 0.0f;
            DrawShaderPass(NeedSharpen ? PostSharpenShader_.Get() : CopyShader_.Get(),
                RgbSrv, nullptr, nullptr, TargetRtv, DstRect, PassParams);
            return true;
        }

        // Case B: 非 1:1 缩放 -> Pass 1（放大用 FSR 1.0 EASU，缩小用自适应 Lanczos-2 AR）+ Pass 2（5-tap 锐化）。
        ShaderParams ScaleParams{};
        ScaleParams.SrcW = static_cast<float>(RgbTexW);
        ScaleParams.SrcH = static_cast<float>(RgbTexH);
        ScaleParams.InvSrcW = 1.0f / std::max(1.0f, ScaleParams.SrcW);
        ScaleParams.InvSrcH = 1.0f / std::max(1.0f, ScaleParams.SrcH);
        ScaleParams.ValidW = static_cast<float>(ValidW);
        ScaleParams.ValidH = static_cast<float>(ValidH);
        ScaleParams.DstW = static_cast<float>(DstW);
        ScaleParams.DstH = static_cast<float>(DstH);
        ScaleParams.Param0 = 0.85f; // Lanczos-2 反振铃混合系数。
        auto* ScaleShader = IsUpscale ? FsrEasuShader_.Get() : Lanczos2ArShader_.Get();

        if (!NeedSharpen)
        {
            DrawShaderPass(ScaleShader, RgbSrv, nullptr, nullptr, TargetRtv, DstRect, ScaleParams);
            return true;
        }
        if (!EnsureIntermediateTex(DstW, DstH, StageTex_, StageRtv_, StageSrv_, StageW_, StageH_))
        {
            DrawShaderPass(ScaleShader, RgbSrv, nullptr, nullptr, TargetRtv, DstRect, ScaleParams);
            return true;
        }
        const RECT StageRect{0, 0, static_cast<LONG>(DstW), static_cast<LONG>(DstH)};
        DrawShaderPass(ScaleShader, RgbSrv, nullptr, nullptr, StageRtv_.Get(), StageRect, ScaleParams);

        ShaderParams SharpenParams{};
        SharpenParams.SrcW = static_cast<float>(DstW);
        SharpenParams.SrcH = static_cast<float>(DstH);
        SharpenParams.InvSrcW = 1.0f / static_cast<float>(DstW);
        SharpenParams.InvSrcH = 1.0f / static_cast<float>(DstH);
        SharpenParams.ValidW = static_cast<float>(DstW);
        SharpenParams.ValidH = static_cast<float>(DstH);
        SharpenParams.DstW = static_cast<float>(DstW);
        SharpenParams.DstH = static_cast<float>(DstH);
        SharpenParams.Param0 = Sharpness;
        SharpenParams.Param1 = Overshoot;
        DrawShaderPass(PostSharpenShader_.Get(), StageSrv_.Get(), nullptr, nullptr, TargetRtv, DstRect, SharpenParams);
        return true;
    }

    auto DxgiSurface::Prepare(GstD3D11Device* IncomingDev, UINT ClientW, UINT ClientH, UINT TexW,
        UINT TexH) noexcept -> bool
    {
        if (!IncomingDev || !Window_ || !IsWindow(Window_))
        {
            return false;
        }
        if (GstDevice_ != IncomingDev)
        {
            Reset();
            auto* RawDev = gst_d3d11_device_get_device_handle(IncomingDev);
            auto* RawCtx = gst_d3d11_device_get_device_context_handle(IncomingDev);
            if (!RawDev || !RawCtx)
            {
                return false;
            }
            ComPtr<ID3D11VideoDevice> VidDev;
            ComPtr<ID3D11VideoContext> VidCtx;
            if (FAILED(RawDev->QueryInterface(IID_PPV_ARGS(VidDev.GetAddressOf()))) ||
                FAILED(RawCtx->QueryInterface(IID_PPV_ARGS(VidCtx.GetAddressOf()))))
            {
                return false;
            }
            GstDevice_ = static_cast<GstD3D11Device*>(gst_object_ref(IncomingDev));
            // 桌面端与手机端统一限制 DXGI 帧队列深度为 1 并提升 GPU 线程优先级，消除默认 3 帧隐藏上屏延迟（-20~50ms）。
            ComPtr<IDXGIDevice1> Dxgi;
            if (SUCCEEDED(RawDev->QueryInterface(IID_PPV_ARGS(Dxgi.GetAddressOf()))))
            {
                (void)Dxgi->SetMaximumFrameLatency(1);
                (void)Dxgi->SetGPUThreadPriority(7);
            }
            Device_ = RawDev;
            Context_ = RawCtx;
            VideoDevice_ = std::move(VidDev);
            VideoContext_ = std::move(VidCtx);
        }

        if (!SwapChain_)
        {
            auto* RawFactory = gst_d3d11_device_get_dxgi_factory_handle(GstDevice_);
            ComPtr<IDXGIFactory2> Factory2;
            if (!RawFactory || FAILED(RawFactory->QueryInterface(IID_PPV_ARGS(Factory2.GetAddressOf()))))
            {
                return false;
            }
            BOOL AllowTearing = FALSE;
            ComPtr<IDXGIFactory5> Factory5;
            if (Mode_ == SurfaceMode::Desktop && SUCCEEDED(Factory2.As(&Factory5)))
            {
                (void)Factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &AllowTearing,
                    sizeof(AllowTearing));
            }
            TearingSupported_ = AllowTearing != FALSE;
            const UINT WaitableFlag = Mode_ == SurfaceMode::Desktop
                ? DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT
                : 0u;
            SwapFlags_ = (TearingSupported_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u) | WaitableFlag;

            DXGI_SWAP_CHAIN_DESC1 Desc{};
            Desc.Width = ClientW;
            Desc.Height = ClientH;
            Desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            Desc.Stereo = FALSE;
            Desc.SampleDesc = {1, 0};
            Desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            // 桌面端使用三缓冲 Flip-Discard + SetMaximumFrameLatency(1)：保持 1 帧低延迟同时消除 120~165Hz 窗口化与 DWM 争抢缓冲引起的微卡顿。
            Desc.BufferCount = Mode_ == SurfaceMode::Desktop ? 3u : 2u;
            Desc.Scaling = Mode_ == SurfaceMode::Desktop ? DXGI_SCALING_NONE : DXGI_SCALING_STRETCH;
            Desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            Desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            Desc.Flags = SwapFlags_;

            HRESULT CreateHr = Factory2->CreateSwapChainForHwnd(Device_.Get(), Window_, &Desc, nullptr, nullptr,
                SwapChain_.ReleaseAndGetAddressOf());
            if (FAILED(CreateHr) && Desc.Scaling == DXGI_SCALING_NONE)
            {
                Desc.Scaling = DXGI_SCALING_STRETCH;
                CreateHr = Factory2->CreateSwapChainForHwnd(Device_.Get(), Window_, &Desc, nullptr, nullptr,
                    SwapChain_.ReleaseAndGetAddressOf());
            }
            if (FAILED(CreateHr))
            {
                if (Mode_ == SurfaceMode::Phone)
                    return false;
                // 部分虚拟显卡/远程会话环境不支持 ALLOW_TEARING 或 WAITABLE_OBJECT，逐级回退至纯 Flip-Discard。
                TearingSupported_ = false;
                SwapFlags_ = WaitableFlag;
                Desc.Flags = SwapFlags_;
                if (FAILED(Factory2->CreateSwapChainForHwnd(Device_.Get(), Window_, &Desc, nullptr, nullptr,
                        SwapChain_.ReleaseAndGetAddressOf())))
                {
                    SwapFlags_ = 0u;
                    Desc.Flags = 0u;
                    if (FAILED(Factory2->CreateSwapChainForHwnd(Device_.Get(), Window_, &Desc, nullptr, nullptr,
                            SwapChain_.ReleaseAndGetAddressOf())))
                    {
                        return false;
                    }
                }
            }
            if ((SwapFlags_ & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0)
            {
                ComPtr<IDXGISwapChain2> Swap2;
                if (SUCCEEDED(SwapChain_.As(&Swap2)))
                {
                    (void)Swap2->SetMaximumFrameLatency(1);
                    FrameLatencyWaitable_ = Swap2->GetFrameLatencyWaitableObject();
                }
            }
            (void)Factory2->MakeWindowAssociation(Window_,
                DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
            SwapW_ = ClientW;
            SwapH_ = ClientH;
        }
        else if (SwapW_ != ClientW || SwapH_ != ClientH)
        {
            BackbufferRtv_.Reset();
            OutputView_.Reset();
            if (FAILED(SwapChain_->ResizeBuffers(0, ClientW, ClientH, DXGI_FORMAT_UNKNOWN, SwapFlags_)))
            {
                Reset();
                return false;
            }
            SwapW_ = ClientW;
            SwapH_ = ClientH;
        }

        const bool SrcChanged = SrcW_ != TexW || SrcH_ != TexH;
        if (SrcChanged)
        {
            MoveScratch_.Reset();
            CanvasSrv_.Reset();
            CanvasRtv_.Reset();
            Canvas_.Reset();
            HasRegions_ = false;
            FallbackInputTex_.Reset();
            SrcW_ = TexW;
            SrcH_ = TexH;
        }

        // 修复旧版窗口放大/全屏后 Enumerator 仍停留在初始小窗口 OutputWidth/Height 的缺陷，
        // 同时保持回退 VideoProcessor 路径始终与最新交换链物理像素对齐。
        if (!Enumerator_ || !Processor_ || SrcChanged || VpOutW_ != ClientW || VpOutH_ != ClientH)
        {
            OutputView_.Reset();
            Processor_.Reset();
            Enumerator_.Reset();
            D3D11_VIDEO_PROCESSOR_CONTENT_DESC Content{};
            Content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
            Content.InputWidth = TexW;
            Content.InputHeight = TexH;
            Content.OutputWidth = ClientW;
            Content.OutputHeight = ClientH;
            Content.Usage = D3D11_VIDEO_USAGE_OPTIMAL_QUALITY;
            if (FAILED(VideoDevice_->CreateVideoProcessorEnumerator(&Content,
                    Enumerator_.ReleaseAndGetAddressOf())) ||
                FAILED(VideoDevice_->CreateVideoProcessor(Enumerator_.Get(), 0,
                    Processor_.ReleaseAndGetAddressOf())))
            {
                return false;
            }
            VpOutW_ = ClientW;
            VpOutH_ = ClientH;
        }
        return EnsureOutputView();
    }

    auto DxgiSurface::Present(GstSample* Sample, const ScreenDelta* Delta, bool Repaint) noexcept -> bool
    {
        if (!Delta && !Repaint) HasRegions_ = false;
        if (!Sample || !Window_ || !IsWindow(Window_))
        {
            return false;
        }
        RECT Client{};
        if (!GetClientRect(Window_, &Client))
        {
            return false;
        }
        const int ClientW = Client.right - Client.left;
        const int ClientH = Client.bottom - Client.top;
        if (ClientW <= 0 || ClientH <= 0)
        {
            return false;
        }
        GstCaps* Caps = gst_sample_get_caps(Sample);
        GstBuffer* Buf = gst_sample_get_buffer(Sample);
        if (!Caps || !Buf)
        {
            return false;
        }
        GstVideoInfo Info{};
        if (!gst_video_info_from_caps(&Info, Caps) || Info.width <= 0 || Info.height <= 0)
        {
            return false;
        }
        GstMemory* Mem = gst_buffer_peek_memory(Buf, 0);
        if (!Mem)
        {
            return false;
        }
        const bool IsY444Fmt = Info.finfo && Info.finfo->format == GST_VIDEO_FORMAT_Y444;
        const auto& CudaApi = LoadGstCudaApi();
        const bool IsCudaY444 = IsY444Fmt && CudaApi.Ready() && CudaApi.IsCudaMemory(Mem);

        ID3D11ShaderResourceView* Y444PlaneSrvs[3] = {nullptr, nullptr, nullptr};
        ComPtr<ID3D11ShaderResourceView> LocalY444Srvs[3];
        ComPtr<ID3D11Texture2D> SrcTex;
        D3D11_TEXTURE2D_DESC SrcDesc{};
        UINT SubIdx = 0;
        bool IsPlanarY444 = false;
        GstD3D11Device* ActiveLockDev = nullptr;

        if (IsCudaY444)
        {
            if (!UploadCudaY444(Buf, Info, static_cast<UINT>(ClientW), static_cast<UINT>(ClientH)))
            {
                return false;
            }
            ActiveLockDev = GstDevice_;
            Y444PlaneSrvs[0] = Y444Srv_[0].Get();
            Y444PlaneSrvs[1] = Y444Srv_[1].Get();
            Y444PlaneSrvs[2] = Y444Srv_[2].Get();
            SrcDesc.Width = Y444W_;
            SrcDesc.Height = Y444H_;
            IsPlanarY444 = true;
        }
        else
        {
            if (!gst_is_d3d11_memory(Mem))
            {
                return false;
            }
            auto* D3dMem = GST_D3D11_MEMORY_CAST(Mem);
            if (!D3dMem->device)
            {
                return false;
            }
            const guint MemCount = gst_buffer_n_memory(Buf);
            const guint UploadCount = (IsY444Fmt && MemCount >= 3) ? 3u : 1u;
            for (guint M = 0; M < UploadCount; ++M)
            {
                GstMemory* PlaneMem = gst_buffer_peek_memory(Buf, M);
                if (PlaneMem && GST_MEMORY_FLAG_IS_SET(PlaneMem, GST_D3D11_MEMORY_TRANSFER_NEED_UPLOAD))
                {
                    GstMapInfo Upload{};
                    if (!gst_memory_map(PlaneMem, &Upload, static_cast<GstMapFlags>(GST_MAP_READ | GST_MAP_D3D11)))
                        return false;
                    gst_memory_unmap(PlaneMem, &Upload);
                }
            }
            ActiveLockDev = D3dMem->device;
        }

        if (!ActiveLockDev)
        {
            return false;
        }
        D3d11DeviceLock DevLock(ActiveLockDev);
        if (!IsPlanarY444)
        {
            auto* D3dMem = GST_D3D11_MEMORY_CAST(Mem);
            auto* RawRes = gst_d3d11_memory_get_resource_handle(D3dMem);
            if (!RawRes || FAILED(RawRes->QueryInterface(IID_PPV_ARGS(SrcTex.GetAddressOf()))))
            {
                return false;
            }
            SrcTex->GetDesc(&SrcDesc);
            if (!Prepare(D3dMem->device, static_cast<UINT>(ClientW), static_cast<UINT>(ClientH),
                    SrcDesc.Width, SrcDesc.Height))
            {
                return false;
            }
            SubIdx = gst_d3d11_memory_get_subresource_index(D3dMem);
            if (IsY444Fmt && gst_buffer_n_memory(Buf) >= 3)
            {
                bool AllPlanesOk = true;
                for (guint P = 0; P < 3; ++P)
                {
                    GstMemory* PlaneMem = gst_buffer_peek_memory(Buf, P);
                    if (!PlaneMem || !gst_is_d3d11_memory(PlaneMem))
                    {
                        AllPlanesOk = false;
                        break;
                    }
                    auto* PlaneD3d = GST_D3D11_MEMORY_CAST(PlaneMem);
                    auto* PlaneRaw = gst_d3d11_memory_get_resource_handle(PlaneD3d);
                    ComPtr<ID3D11Texture2D> PlaneTex;
                    if (!PlaneRaw || FAILED(PlaneRaw->QueryInterface(IID_PPV_ARGS(PlaneTex.GetAddressOf()))))
                    {
                        AllPlanesOk = false;
                        break;
                    }
                    D3D11_TEXTURE2D_DESC PlaneDesc{};
                    PlaneTex->GetDesc(&PlaneDesc);
                    const UINT PlaneSlice = gst_d3d11_memory_get_subresource_index(PlaneD3d);
                    if ((PlaneDesc.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0 &&
                        CreateR8PlaneSrv(Device_.Get(), PlaneTex.Get(), PlaneSlice, LocalY444Srvs[P]))
                    {
                        Y444PlaneSrvs[P] = LocalY444Srvs[P].Get();
                    }
                    else
                    {
                        if (Y444W_ != PlaneDesc.Width || Y444H_ != PlaneDesc.Height || !Y444Tex_[P])
                        {
                            ReleaseCudaY444();
                            D3D11_TEXTURE2D_DESC CopyDesc{};
                            CopyDesc.Width = PlaneDesc.Width;
                            CopyDesc.Height = PlaneDesc.Height;
                            CopyDesc.MipLevels = 1;
                            CopyDesc.ArraySize = 1;
                            CopyDesc.Format = DXGI_FORMAT_R8_UNORM;
                            CopyDesc.SampleDesc = {1, 0};
                            CopyDesc.Usage = D3D11_USAGE_DEFAULT;
                            CopyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                            for (guint Q = 0; Q < 3; ++Q)
                            {
                                if (FAILED(Device_->CreateTexture2D(&CopyDesc, nullptr,
                                        Y444Tex_[Q].ReleaseAndGetAddressOf())) ||
                                    !CreateR8PlaneSrv(Device_.Get(), Y444Tex_[Q].Get(), 0, Y444Srv_[Q]))
                                {
                                    ReleaseCudaY444();
                                    AllPlanesOk = false;
                                    break;
                                }
                            }
                            if (!AllPlanesOk) break;
                            Y444W_ = PlaneDesc.Width;
                            Y444H_ = PlaneDesc.Height;
                        }
                        Context_->CopySubresourceRegion(
                            Y444Tex_[P].Get(), 0, 0, 0, 0, PlaneTex.Get(), PlaneSlice, nullptr);
                        Y444PlaneSrvs[P] = Y444Srv_[P].Get();
                    }
                }
                IsPlanarY444 = AllPlanesOk;
            }
        }

        const bool IsRgb = !IsPlanarY444 && IsRgbFormat(SrcDesc.Format);
        const bool IsBt601 = Info.colorimetry.matrix == GST_VIDEO_COLOR_MATRIX_BT601;
        const bool IsFullRange = IsRgb || Info.colorimetry.range == GST_VIDEO_COLOR_RANGE_0_255;
        const RECT FullSrcRect{0, 0, Info.width, Info.height};
        const auto Rects = ComputePresentRects(Mode_, ClientW, ClientH, Info.width, Info.height, ZoomOneToOne_);
        const RECT SrcRect = Rects.Src;
        const RECT DstRect = Rects.Dst;
        const UINT OriginX = static_cast<UINT>(std::max<LONG>(0, SrcRect.left));
        const UINT OriginY = static_cast<UINT>(std::max<LONG>(0, SrcRect.top));
        const UINT SrcCropW = static_cast<UINT>(std::max<LONG>(1, SrcRect.right - SrcRect.left));
        const UINT SrcCropH = static_cast<UINT>(std::max<LONG>(1, SrcRect.bottom - SrcRect.top));
        const RECT TargetRect{0, 0, ClientW, ClientH};

        // 局部增量合成：优先在原生分辨率 BGRA 画布上合成移动、图块和稀疏矩形。
        const bool UseCanvas = Delta != nullptr || (Repaint && HasRegions_);
        if (UseCanvas)
        {
            if (Delta && (Delta->Width != static_cast<unsigned>(Info.width) ||
                Delta->Height != static_cast<unsigned>(Info.height))) return false;
            if (!HasRegions_)
            {
                if (!Delta || Delta->Sequence != 1) return false;
                if (!Canvas_)
                {
                    D3D11_TEXTURE2D_DESC Desc{};
                    Desc.Width = SrcDesc.Width;
                    Desc.Height = SrcDesc.Height;
                    Desc.MipLevels = Desc.ArraySize = Desc.SampleDesc.Count = 1;
                    Desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                    Desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                    if (FAILED(Device_->CreateTexture2D(&Desc, nullptr, &Canvas_)) ||
                        FAILED(Device_->CreateRenderTargetView(Canvas_.Get(), nullptr, &CanvasRtv_)))
                    {
                        CanvasRtv_.Reset();
                        Canvas_.Reset();
                        return false;
                    }
                    ComPtr<ID3D11ShaderResourceView> Unused;
                    if (!CreateSliceSrvs(Device_.Get(), Canvas_.Get(), DXGI_FORMAT_B8G8R8A8_UNORM, 0,
                            CanvasSrv_, Unused))
                    {
                        CanvasSrv_.Reset();
                    }
                }
                bool Initialized = false;
                if (IsPlanarY444)
                {
                    Initialized = RenderY444WithShader(Y444PlaneSrvs[0], Y444PlaneSrvs[1],
                        Y444PlaneSrvs[2], SrcDesc.Width, SrcDesc.Height, CanvasRtv_.Get(),
                        SrcDesc.Width, SrcDesc.Height, FullSrcRect, static_cast<UINT>(Info.width),
                        static_cast<UINT>(Info.height), IsFullRange, IsBt601, false, false);
                }
                else if (SrcDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM)
                {
                    Context_->CopySubresourceRegion(
                        Canvas_.Get(), 0, 0, 0, 0, SrcTex.Get(), SubIdx, nullptr);
                    Initialized = true;
                }
                else
                {
                    Initialized = RenderWithShader(SrcTex.Get(), SrcDesc, SubIdx, CanvasRtv_.Get(),
                        SrcDesc.Width, SrcDesc.Height, FullSrcRect, static_cast<UINT>(Info.width),
                        static_cast<UINT>(Info.height), IsFullRange, IsBt601, false, false);
                }
                if (!Initialized && SrcTex)
                {
                    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC InDesc{};
                    InDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
                    InDesc.Texture2D.ArraySlice = SubIdx;
                    ComPtr<ID3D11VideoProcessorInputView> InitIn;
                    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC Output{};
                    Output.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
                    ComPtr<ID3D11VideoProcessorOutputView> Surface;
                    if (FAILED(VideoDevice_->CreateVideoProcessorInputView(
                            SrcTex.Get(), Enumerator_.Get(), &InDesc, &InitIn)) ||
                        FAILED(VideoDevice_->CreateVideoProcessorOutputView(
                            Canvas_.Get(), Enumerator_.Get(), &Output, &Surface)))
                    {
                        return false;
                    }
                    D3D11_VIDEO_PROCESSOR_COLOR_SPACE InColor{};
                    InColor.YCbCr_Matrix = IsBt601 ? 0u : 1u;
                    InColor.Nominal_Range = IsFullRange ? 2u : 1u;
                    D3D11_VIDEO_PROCESSOR_COLOR_SPACE OutColor{};
                    OutColor.Nominal_Range = 2u;
                    VideoContext_->VideoProcessorSetStreamColorSpace(Processor_.Get(), 0, &InColor);
                    VideoContext_->VideoProcessorSetOutputColorSpace(Processor_.Get(), &OutColor);
                    VideoContext_->VideoProcessorSetStreamAutoProcessingMode(Processor_.Get(), 0, FALSE);
                    VideoContext_->VideoProcessorSetStreamSourceRect(Processor_.Get(), 0, TRUE, &FullSrcRect);
                    VideoContext_->VideoProcessorSetStreamDestRect(Processor_.Get(), 0, TRUE, &FullSrcRect);
                    VideoContext_->VideoProcessorSetOutputTargetRect(Processor_.Get(), TRUE, &FullSrcRect);
                    D3D11_VIDEO_PROCESSOR_STREAM Stream{};
                    Stream.Enable = TRUE;
                    Stream.pInputSurface = InitIn.Get();
                    if (FAILED(VideoContext_->VideoProcessorBlt(Processor_.Get(), Surface.Get(), 0, 1, &Stream)))
                        return false;
                }
            }
            if (!Canvas_) return false;
            if (Delta)
            {
                CanvasWidth_ = Delta->Width;
                CanvasHeight_ = Delta->Height;
                if (CanvasWidth_ > SrcDesc.Width || CanvasHeight_ > SrcDesc.Height) return false;
                const auto& Move = Delta->Move;
                const auto& Tile = Delta->Tile;
                const auto& Box = Tile.Box;
                if (Box.W && (!Tile.Fits(CanvasWidth_, CanvasHeight_) ||
                    Tile.Colors.size() != Box.W * Box.H)) return false;
                if (Move.From.W)
                {
                    if (!Move.Fits(CanvasWidth_, CanvasHeight_)) return false;
                    const auto& R = Move.From;
                    D3D11_TEXTURE2D_DESC Temp{};
                    if (MoveScratch_) MoveScratch_->GetDesc(&Temp);
                    if (!MoveScratch_ || Temp.Width < R.W || Temp.Height < R.H)
                    {
                        Canvas_->GetDesc(&Temp);
                        Temp.Width = R.W;
                        Temp.Height = R.H;
                        Temp.BindFlags = 0;
                        MoveScratch_.Reset();
                        if (FAILED(Device_->CreateTexture2D(&Temp, nullptr, &MoveScratch_))) return false;
                    }
                    // 源与目标可能重叠，按更新前的内容复制。
                    const D3D11_BOX From{R.X, R.Y, 0, R.X + R.W, R.Y + R.H, 1};
                    const D3D11_BOX Local{0, 0, 0, R.W, R.H, 1};
                    Context_->CopySubresourceRegion(MoveScratch_.Get(), 0, 0, 0, 0, Canvas_.Get(), 0, &From);
                    Context_->CopySubresourceRegion(Canvas_.Get(), 0, Move.X, Move.Y, 0, MoveScratch_.Get(), 0, &Local);
                }
                if (Box.W)
                {
                    const D3D11_BOX Target{Box.X, Box.Y, 0, Box.X + Box.W, Box.Y + Box.H, 1};
                    Context_->UpdateSubresource(Canvas_.Get(), 0, &Target, Tile.Colors.data(), Box.W * 4, 0);
                }
                if (!Delta->Rects.empty())
                {
                    std::array<std::uint32_t, ScreenDelta::MaxPixels> Fill;
                    for (const auto& R : Delta->Rects)
                    {
                        if (!R.Width || !R.Height || R.Left >= CanvasWidth_ || R.Top >= CanvasHeight_ ||
                            R.Width > CanvasWidth_ - R.Left || R.Height > CanvasHeight_ - R.Top ||
                            R.Width * R.Height > Fill.size()) return false;
                        const D3D11_BOX RectBox{R.Left, R.Top, 0, R.Left + R.Width, R.Top + R.Height, 1};
                        std::fill_n(Fill.begin(), R.Width * R.Height, R.Bgra);
                        Context_->UpdateSubresource(Canvas_.Get(), 0, &RectBox, Fill.data(), R.Width * 4, 0);
                    }
                }
                HasRegions_ = true;
            }
        }

        // 主路径：Waitable SwapChain 排空后直接低 3D 着色器上屏。
        if (FrameLatencyWaitable_)
        {
            (void)WaitForSingleObjectEx(FrameLatencyWaitable_, 4, TRUE);
        }
        bool Rendered = false;
        if (EnsureBackbufferRtv())
        {
            if (UseCanvas)
            {
                D3D11_TEXTURE2D_DESC CanvasDesc{};
                Canvas_->GetDesc(&CanvasDesc);
                Rendered = RenderWithShader(Canvas_.Get(), CanvasDesc, 0, BackbufferRtv_.Get(),
                    static_cast<UINT>(ClientW), static_cast<UINT>(ClientH), DstRect,
                    SrcCropW, SrcCropH,
                    true, false, true, true, OriginX, OriginY);
            }
            else if (IsPlanarY444)
            {
                Rendered = RenderY444WithShader(Y444PlaneSrvs[0], Y444PlaneSrvs[1],
                    Y444PlaneSrvs[2], SrcDesc.Width, SrcDesc.Height, BackbufferRtv_.Get(),
                    static_cast<UINT>(ClientW), static_cast<UINT>(ClientH), DstRect,
                    SrcCropW, SrcCropH,
                    IsFullRange, IsBt601, true, true, OriginX, OriginY);
            }
            else
            {
                Rendered = RenderWithShader(SrcTex.Get(), SrcDesc, SubIdx, BackbufferRtv_.Get(),
                    static_cast<UINT>(ClientW), static_cast<UINT>(ClientH), DstRect,
                    SrcCropW, SrcCropH,
                    IsFullRange, IsBt601, true, true, OriginX, OriginY);
            }
        }

        // 回退路径：若显卡或像素格式不支持着色器直出，回退到已对齐输出尺寸的 VideoProcessorBlt。
        if (!Rendered)
        {
            if (!UseCanvas && !SrcTex)
            {
                return false;
            }
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC InDesc{};
            InDesc.FourCC = 0;
            InDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            InDesc.Texture2D.MipSlice = 0;
            InDesc.Texture2D.ArraySlice = UseCanvas ? 0u : SubIdx;
            ID3D11Texture2D* InputTex = UseCanvas ? Canvas_.Get() : SrcTex.Get();

            ComPtr<ID3D11VideoProcessorInputView> InputView;
            if (FAILED(VideoDevice_->CreateVideoProcessorInputView(
                    InputTex, Enumerator_.Get(), &InDesc, InputView.GetAddressOf())))
            {
                if (UseCanvas) return false;
                if (!FallbackInputTex_ || FallbackFmt_ != SrcDesc.Format)
                {
                    D3D11_TEXTURE2D_DESC CopyDesc{};
                    CopyDesc.Width = SrcDesc.Width;
                    CopyDesc.Height = SrcDesc.Height;
                    CopyDesc.MipLevels = 1;
                    CopyDesc.ArraySize = 1;
                    CopyDesc.Format = SrcDesc.Format;
                    CopyDesc.SampleDesc = {1, 0};
                    CopyDesc.Usage = D3D11_USAGE_DEFAULT;
                    CopyDesc.BindFlags = D3D11_BIND_DECODER;
                    if (FAILED(Device_->CreateTexture2D(&CopyDesc, nullptr,
                            FallbackInputTex_.ReleaseAndGetAddressOf())))
                    {
                        return false;
                    }
                    FallbackFmt_ = SrcDesc.Format;
                }
                Context_->CopySubresourceRegion(
                    FallbackInputTex_.Get(), 0, 0, 0, 0, SrcTex.Get(), SubIdx, nullptr);
                InDesc.Texture2D.ArraySlice = 0;
                if (FAILED(VideoDevice_->CreateVideoProcessorInputView(FallbackInputTex_.Get(),
                        Enumerator_.Get(), &InDesc, InputView.GetAddressOf())))
                {
                    return false;
                }
            }

            D3D11_VIDEO_PROCESSOR_COLOR_SPACE InColor{};
            InColor.Usage = 0;
            InColor.RGB_Range = 0;
            InColor.YCbCr_Matrix = (UseCanvas || !IsBt601) ? 1u : 0u;
            InColor.YCbCr_xvYCC = 0;
            InColor.Nominal_Range = (UseCanvas || IsFullRange) ? 2u : 1u;
            VideoContext_->VideoProcessorSetStreamColorSpace(Processor_.Get(), 0, &InColor);

            D3D11_VIDEO_PROCESSOR_COLOR_SPACE OutColor{};
            OutColor.Usage = 0;
            OutColor.RGB_Range = 0;
            OutColor.Nominal_Range = 2;
            VideoContext_->VideoProcessorSetOutputColorSpace(Processor_.Get(), &OutColor);
            VideoContext_->VideoProcessorSetStreamAutoProcessingMode(Processor_.Get(), 0, FALSE);

            D3D11_VIDEO_COLOR Black{};
            Black.RGBA = {0.0f, 0.0f, 0.0f, 1.0f};
            VideoContext_->VideoProcessorSetOutputBackgroundColor(Processor_.Get(), FALSE, &Black);

            VideoContext_->VideoProcessorSetStreamSourceRect(Processor_.Get(), 0, TRUE, &SrcRect);
            VideoContext_->VideoProcessorSetStreamDestRect(Processor_.Get(), 0, TRUE, &DstRect);
            VideoContext_->VideoProcessorSetOutputTargetRect(Processor_.Get(), TRUE, &TargetRect);

            D3D11_VIDEO_PROCESSOR_STREAM Stream{};
            Stream.Enable = TRUE;
            Stream.pInputSurface = InputView.Get();
            if (FAILED(VideoContext_->VideoProcessorBlt(Processor_.Get(), OutputView_.Get(), 0, 1, &Stream)))
            {
                return false;
            }
        }

        const UINT PresentFlags = TearingSupported_ ? DXGI_PRESENT_ALLOW_TEARING : 0u;
        const bool TrackTime = LatencyLab().Enabled();
        const auto PresentStart = TrackTime ? QueryLatencyTick() : 0;
        const HRESULT Hr = SwapChain_->Present(0, PresentFlags);
        if (TrackTime && Hr == S_OK)
        {
            const auto PresentEnd = QueryLatencyTick();
            LatencyLab().RecordAt(LatencyStage::T9Present,
                static_cast<std::uint64_t>(GST_BUFFER_PTS(Buf)), PresentEnd,
                Info.width, Info.height);
            LastGpuPresentMs_ = static_cast<double>(PresentEnd - PresentStart) * 1000.0 /
                static_cast<double>(QueryLatencyFrequency());
        }
        if (Hr == S_OK)
        {
            if (IsCudaY444 || !IsY444Fmt)
            {
                ++ZeroCopyFrames_;
            }
            else
            {
                ++CrossAdapterCopyFrames_;
            }
        }
        if (Hr == DXGI_ERROR_DEVICE_REMOVED || Hr == DXGI_ERROR_DEVICE_RESET)
        {
            Reset();
        }
        return Hr == S_OK;
    }
} // namespace lr::media::detail
