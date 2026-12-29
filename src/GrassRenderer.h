#pragma once

#include "Config.h"
#include "DistantGrass.h"
#include "GrassMeshCache.h"
#include "SeasonRouter.h"

#include <RE/Bethesda/BSGraphics.h>
#include <RE/Bethesda/Calendar.h>
#include <RE/Bethesda/Main.h>
#include <RE/Bethesda/PlayerCharacter.h>
#include <RE/Bethesda/ProcessLists.h>
#include <RE/Bethesda/TESCamera.h>
#include <RE/Bethesda/UI.h>
#include <RE/NetImmerse/NiCamera.h>
#include <RE/NetImmerse/NiNode.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <wrl/client.h>

#ifdef ERROR
#undef ERROR
#endif
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif

namespace SGC::GrassRenderer
{
	using Microsoft::WRL::ComPtr;
	using Present_t = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
	using OMSetRT_t = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*);

struct alignas(16) FrameCB
	{
		float viewProj[16]{};
		float eyePos[3]{};
		float time = 0.0f;
		float tint[4]{ 0.45f, 0.52f, 0.28f, 1.0f };
		float screenInfo[4]{ 1920.0f, 1080.0f, 0.0f, 0.0f };  // xy = backbuffer w,h; z = useDepthSRV (1/0); w = useDiffuseTex
		float depthInfo[4]{ 1920.0f, 1080.0f, 0.0f, 0.0f };   // xy = depthSRV w,h; z = debugBands; w = ambient
		float actors[6][4]{};                                  // xyz = foot worldPos, w = bend radius (0 = unused)
		float reactParams[4]{ 62.0f, 30.0f, 4.0f, 1.0f };      // x = bendStrength, y = bendFlatten, z = windStrength, w = hdrBrightness
		float backendInfo[4]{ 0.0f, 0.0f, 0.0f, 0.22f };       // x = hasCS (b5 live), y = hasENB, z = pipboyLightOn, w = alphaTestRef
		float lodParams[4]{ 1.0f, 0.65f, 0.12f, 0.0f };        // x = midFarBrightness, y = fogBlend, z = pipboyLight, w = hasNormMap (bit 0) / hasTan (negative? no, use separate check below)
	};

	struct TuftVertex
	{
		float pos[3];
		float uv[2];
		float norm[3];
		float color[4];
		float tan[3];
	};

	struct GpuInstance
	{
		float row0[4];  // m00, m01, m02, tx
		float row1[4];  // m10, m11, m12, ty
		float row2[4];  // m20, m21, m22, tz
		float meta[4];  // scale, fade, 0, 0
	};

	inline constexpr const char* kGrassHLSL = R"(
cbuffer FrameCB : register(b0)
{
    row_major float4x4 gViewProj;
    float3 gEyePos;
    float  gTime;
    float4 gTint;
    float4 gScreenInfo; // xy = backbuffer w,h, z = useDepthSRV, w = useDiffuseTex
    float4 gDepthInfo;  // xy = depthSRV w,h, z = debugBands, w = ambient
    float4 gActors[6];  // xyz = foot worldPos, w = bend radius (0 = unused)
    float4 gReact;      // x = bendStrength, y = bendFlatten, z = windStrength, w = hdrBrightness
    float4 gBackend;    // x = hasCS (SharedData b5 live), y = hasENB, z = pipboyLightOn
    float4 gLodParams;  // x = midFarBrightness, y = fogBlend, z = pipboyLight
};

// Optional FO4 Community Shaders SharedData constant buffer (read-only; only read when gBackend.x > 0.5).
cbuffer CSSharedData : register(b5)
{
    float4 cs_WaterData[25];
    float4 cs_DirLightDirection;
    float4 cs_DirLightColor;
    float4 cs_SunDirection;
    float4 cs_SunColor;
    float4 cs_MasserDirection;
    float4 cs_MasserColor;
    float4 cs_SecundaDirection;
    float4 cs_SecundaColor;
    float4 cs_CameraData;
    float4 cs_BufferDim;
    float  cs_Timer;
    uint   cs_FrameCount;
    uint   cs_FrameCountAlwaysActive;
    uint   cs_InInterior;
    uint   cs_HasDirectionalShadows;
    uint   cs_InMapMenu;
    uint   cs_HideSky;
    float  cs_MipBias;
    float  cs_WaterSystemHeight;
    uint   cs_PostWaterComposite;
    uint   cs_ResetHistory;
    uint   cs_TonemapOwner;
    float4 cs_AmbientSHR;
    float4 cs_AmbientSHG;
    float4 cs_AmbientSHB;
    float4 cs_HDRData;
    float  cs_PreExposure;
    float  cs_RcpPreExposure;
    float  cs_PreviousPreExposure;
    float  cs_PreExposureHistoryRatio;
};

Texture2D<float>  gSceneDepth : register(t0);
Texture2D<float4> gDiffuse    : register(t1);
Texture2D<float4> gNormal     : register(t2);
SamplerState      gDepthSamp  : register(s0);
SamplerState      gColorSamp  : register(s1);

struct VSIn
{
    float3 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float3 norm  : NORMAL;
    float4 color : COLOR0;
    float3 tan   : TANGENT;
    float4 row0  : INSTANCE0;
    float4 row1  : INSTANCE1;
    float4 row2  : INSTANCE2;
    float4 meta  : INSTANCE3;
};

struct PSIn
{
    float4 pos     : SV_POSITION;
    float2 uv      : TEXCOORD0;
    float  fade    : TEXCOORD1;
    float  dist    : TEXCOORD2;
    float3 wpos    : TEXCOORD3;
    float  tintVar : TEXCOORD4;
    float3 vnorm   : TEXCOORD5;
    float3 vcol    : TEXCOORD6;
    float3 vtan    : TEXCOORD7;
};

float InstanceHash(float2 p)
{
    float h = sin(dot(p, float2(12.9898, 78.233))) * 43758.5453;
    return frac(h) * 2.0 - 1.0; // -1..+1
}

PSIn VSMain(VSIn input)
{
    PSIn o;
    float3 localPos = input.pos;
    float3 instOrigin = float3(input.row0.w, input.row1.w, input.row2.w);
    float instDist = length(instOrigin - gEyePos);

    // Height-weighted rolling wind waves: roots (z=0) stay glued to the ground with zero stretching.
    float tipWeight = saturate(localPos.z / 48.0);
    float gust = 0.50 + 0.50 * sin(gTime * 0.58 + input.row0.w * 0.0018 + input.row1.w * 0.0021);
    float swayX = sin(gTime * 1.85 + input.row0.w * 0.013 + input.row1.w * 0.017) * 5.5 * gust * gReact.z * tipWeight;
    float swayY = cos(gTime * 1.45 + input.row0.w * 0.011 - input.row1.w * 0.015) * 3.2 * gust * gReact.z * tipWeight;
    localPos.x += swayX;
    localPos.y += swayY;

    float4 lp = float4(localPos, 1.0);
    float3 worldPos;
    worldPos.x = dot(input.row0, lp);
    worldPos.y = dot(input.row1, lp);
    worldPos.z = dot(input.row2, lp);

    // Tier 0 reactive GPU grass bending (only near the player/actors to keep mid/far ultra-fast).
    if (tipWeight > 0.001 && instDist < 1400.0)
    {
        float2 push = float2(0.0, 0.0);
        float flatten = 0.0;
        [unroll]
        for (int i = 0; i < 6; ++i)
        {
            float rad = gActors[i].w;
            if (rad <= 0.0)
                continue;
            float2 d = worldPos.xy - gActors[i].xy;
            float dz = abs(worldPos.z - gActors[i].z);
            float dist = length(d);
            if (dist < rad && dz < 140.0)
            {
                float falloff = smoothstep(rad, 0.0, dist);
                float2 dir = (dist > 0.01) ? (d / dist) : float2(1.0, 0.0);
                push += dir * (falloff * gReact.x);
                flatten = max(flatten, falloff);
            }
        }
        worldPos.xy += push * tipWeight;
        worldPos.z -= flatten * gReact.y * tipWeight;
    }

    o.pos = mul(gViewProj, float4(worldPos, 1.0));
    o.uv = input.uv;
    o.fade = input.meta.y;
    o.dist = length(worldPos - gEyePos);
    o.wpos = worldPos;
    o.tintVar = InstanceHash(instOrigin.xy * 0.031);
    float3 wn = float3(
        dot(input.row0.xyz, input.norm),
        dot(input.row1.xyz, input.norm),
        dot(input.row2.xyz, input.norm));
    float wnLen = dot(wn, wn);
    o.vnorm = (wnLen > 1e-4) ? (wn * rsqrt(wnLen)) : float3(0.0, 0.0, 1.0);
    o.vcol = clamp(input.color.rgb, 0.15, 1.0);
    float3 wt = float3(
        dot(input.row0.xyz, input.tan),
        dot(input.row1.xyz, input.tan),
        dot(input.row2.xyz, input.tan));
    float wtLen = dot(wt, wt);
    o.vtan = (wtLen > 1e-4) ? (wt * rsqrt(wtLen)) : float3(1.0, 0.0, 0.0);
    return o;
}

float4 PSMain(PSIn input) : SV_TARGET
{
    if (gScreenInfo.z > 0.5)
    {
        float2 uv = saturate(input.pos.xy / max(gScreenInfo.xy, float2(1.0, 1.0)));
        int2 maxPx = max(int2(gDepthInfo.xy) - 1, int2(0, 0));
        int2 dpx = clamp(int2(uv * max(gDepthInfo.xy, float2(1.0, 1.0))), int2(0, 0), maxPx);
        // 9-tap conservative minimum depth (±1 and ±2 px cross): seals sub-pixel road seams and bush/fence gaps.
        float sd = gSceneDepth.Load(int3(dpx, 0));
        sd = min(sd, gSceneDepth.Load(int3(clamp(dpx + int2( 1,  0), int2(0, 0), maxPx), 0)));
        sd = min(sd, gSceneDepth.Load(int3(clamp(dpx + int2(-1,  0), int2(0, 0), maxPx), 0)));
        sd = min(sd, gSceneDepth.Load(int3(clamp(dpx + int2( 0,  1), int2(0, 0), maxPx), 0)));
        sd = min(sd, gSceneDepth.Load(int3(clamp(dpx + int2( 0, -1), int2(0, 0), maxPx), 0)));
        sd = min(sd, gSceneDepth.Load(int3(clamp(dpx + int2( 2,  0), int2(0, 0), maxPx), 0)));
        sd = min(sd, gSceneDepth.Load(int3(clamp(dpx + int2(-2,  0), int2(0, 0), maxPx), 0)));
        sd = min(sd, gSceneDepth.Load(int3(clamp(dpx + int2( 0,  2), int2(0, 0), maxPx), 0)));
        sd = min(sd, gSceneDepth.Load(int3(clamp(dpx + int2( 0, -2), int2(0, 0), maxPx), 0)));
        float sceneDepth = sd;
        // Standard D3D11 depth (0=near, 1=far): conservative bias guarantees distant grass strictly loses ties.
        if (input.pos.z >= sceneDepth - 0.000016)
            discard;

        if (gDepthInfo.z > 1.5)
        {
            float3 dcol;
            if (sceneDepth >= 0.9999)      dcol = float3(1.0, 0.0, 1.0);   // MAGENTA = empty/sky/unwritten
            else if (sceneDepth >= 0.995)  dcol = float3(0.15, 0.45, 1.0); // BLUE = far (>3000u)
            else if (sceneDepth >= 0.970)  dcol = float3(0.15, 1.0, 0.25); // GREEN = mid (500..3000u)
            else                           dcol = float3(0.12, 0.12, 0.12);// DARK = near (<500u)
            return float4(dcol, 0.55);
        }
    }

    if (gDepthInfo.z > 0.5 && gDepthInfo.z < 1.5)
    {
        float3 bandCol = (input.dist < 6500.0) ? float3(1.0, 0.15, 0.15) :
                         (input.dist < 12000.0) ? float3(0.15, 1.0, 0.15) :
                         float3(0.20, 0.50, 1.0);
        if (gScreenInfo.w > 0.5)
        {
            float4 tex = gDiffuse.Sample(gColorSamp, input.uv);
            if (tex.a * input.fade < 0.22)
                discard;
            return float4(bandCol, 1.0);
        }
        return float4(bandCol, input.fade);
    }

    // Time-of-day ambient brightness (gDepthInfo.w) + distance fog / aerial perspective
    float ambient = clamp(gDepthInfo.w, 0.03, 1.0);
    float fogFactor = saturate((input.dist - 4000.0) / 14000.0);
    fogFactor = fogFactor * fogFactor * (3.0 - 2.0 * fogFactor);
    float3 dayFog = lerp(float3(0.54, 0.60, 0.64), gTint.rgb * 0.72 + float3(0.24, 0.27, 0.30), 0.30);
    float3 nightFog = float3(0.02, 0.03, 0.05);
    float3 fogCol = lerp(nightFog, dayFog, smoothstep(0.04, 0.80, ambient));
    float tipShade = lerp(0.28, 0.82, saturate(input.uv.y));
    float isLinearHDR = (gScreenInfo.z < 0.5) ? 1.0 : 0.0;
    // Time-of-day sun tint: cool slate-blue at night/dusk, warm golden kiss during twilight/low sun, neutral midday.
    float twilight = smoothstep(0.08, 0.45, ambient) * (1.0 - smoothstep(0.50, 0.92, ambient));
    float3 nightTint = float3(0.55, 0.64, 0.86);
    float3 goldenTint = lerp(float3(1.0, 1.0, 1.0), float3(1.12, 0.90, 0.72), twilight * 0.65);
    float3 sunTint = lerp(nightTint, goldenTint, smoothstep(0.12, 0.65, ambient));

    if (gScreenInfo.w > 0.5)
    {
        float4 tex = gDiffuse.Sample(gColorSamp, input.uv);
        float alpha = tex.a * input.fade;
        float alphaRef = (gBackend.w > 0.05) ? gBackend.w : 0.22;
        if (alpha < alphaRef)
            discard;
        float3 baseCol = lerp(tex.rgb, pow(max(tex.rgb, 0.0), 2.2), isLinearHDR);
        float3 fogLinear = lerp(fogCol, pow(max(fogCol, 0.0), 2.2), isLinearHDR);
        float userMult = max(gReact.w, 0.05);
        float midFarMult = max(gLodParams.x, 0.1);
        float fogBlend = clamp(gLodParams.y, 0.0, 1.0);
        float pipScale = max(gLodParams.z, 0.0);
        float tipMask = saturate(input.uv.y);
        float3 col;

        // 3-tier LOD shading (zero extra draw calls, branched cleanly on input.dist):
        //   Tier 0 (Near:  0..2500u)  -> full wrapped sun + subsurface translucency + tint variance + AO + Pip-Boy
        //   Tier 1 (Mid:   2500..8000u)-> wrapped sun + ambient + tint variance + AO
        //   Tier 2 (Far:   8000..18432u)-> ultra-fast diffuse + live sky haze dissolve
        bool isNear = (input.dist < 2500.0);
        bool isMid  = (!isNear && input.dist < 8000.0);
        float tierMult = isNear ? userMult : (userMult * midFarMult);
        float3 varTint = (isNear || isMid)
            ? float3(1.0 + input.tintVar * 0.09, 1.0 + input.tintVar * 0.05, 1.0 - input.tintVar * 0.07)
            : float3(1.0, 1.0, 1.0);
        // Subtle per-instance tint + baked NIF vertex colors (root AO / tint; 1.0 when absent).
        baseCol *= varTint * input.vcol;

        if (gBackend.x > 0.5)
        {
            // Live FO4 Community Shaders SharedData (b5): matches dust storms, radstorms, fog, sunrise, and midnight!
            float3 amb = max(float3(cs_AmbientSHR.x, cs_AmbientSHG.x, cs_AmbientSHB.x) * 0.28209479, 0.0) * 0.50;
            // Attenuate unshadowed direct sun during low-angle dusk/dawn so shadowed valleys don't glow orange.
            float duskDirScale = smoothstep(0.05, 0.72, ambient);
            float3 dirCol = max(cs_DirLightColor.rgb, 0.0) * (0.18 + 0.82 * duskDirScale);
            float expScale = clamp(cs_PreExposure > 0.001 ? cs_PreExposure : 1.0, 0.5, 4.0);
            float ambLum = dot(amb, float3(0.2126, 0.7152, 0.0722));
            float dirLum = dot(dirCol, float3(0.2126, 0.7152, 0.0722));
            // Natural overcast/rain/fog factor derived solely from live sky-vs-sun irradiance (no hardcoded weather IDs).
            float weatherGloom = saturate(1.0 - dirLum / (ambLum * 2.5 + 0.05));
            float wxFogStart = lerp(3800.0, 550.0, weatherGloom);
            float wxFogSpan  = lerp(13500.0, 4800.0, weatherGloom);
            float wxFog = saturate((input.dist - wxFogStart) / wxFogSpan);
            fogFactor = wxFog * wxFog * (3.0 - 2.0 * wxFog);
            // Match live FO4CS sky/fog color (full SH irradiance in gloom so distant clumps dissolve into blue rain mist instead of crushing black).
            float3 liveFogCol = (amb * 2.0) * expScale * lerp(0.55, 1.25, weatherGloom);
            float lfLum = dot(liveFogCol, float3(0.2126, 0.7152, 0.0722));
            liveFogCol *= 1.0 / (1.0 + lfLum * 0.55);
            float lightLum = ambLum + dirLum;
            if (lightLum > 0.0005)
            {
                // Upward-biased NIF vertex normal keeps clump lighting coherent without harsh flat cards.
                float3 baseN = normalize(lerp(float3(0.0, 0.0, 1.0), normalize(input.vnorm), 0.65));
                if (isNear || isMid)
                {
                    float3 L = normalize(cs_DirLightDirection.xyz + float3(0.0, 0.0, 0.0001));
                    float3 N = baseN;
                    if (isNear && gLodParams.w > 0.5)
                    {
                        // Real BC5/DDS normal map micro-relief (Tier 0 Near only): TBN tangent-space when NIF carries VF_TANGENT.
                        float2 nxy = gNormal.Sample(gColorSamp, input.uv).xy * 2.0 - 1.0;
                        if (gLodParams.w > 1.5)
                        {
                            float3 T = normalize(input.vtan - baseN * dot(baseN, input.vtan) + float3(1e-5, 0.0, 0.0));
                            float3 B = cross(baseN, T);
                            float nz = sqrt(saturate(1.0 - dot(nxy, nxy)));
                            float3 tn = normalize(T * (nxy.x * 0.70) + B * (nxy.y * 0.70) + baseN * nz);
                            N = normalize(lerp(baseN, tn, 0.75));
                        }
                        else
                        {
                            N = normalize(baseN + float3(nxy.x * 0.55, nxy.y * 0.55, 0.0));
                        }
                    }
                    // Wide wrapped N.L keeps sunset/low-sun backside blades from crushing black.
                    float ndl = saturate(dot(N, L) * 0.40 + 0.60);
                    float3 liveLight = amb + dirCol * (0.35 * ndl + 0.08);
                    float bladeAO = lerp(0.32, 1.0, tipMask);
                    col = baseCol * liveLight * bladeAO * expScale * 0.30 * tierMult;
                    if (isNear)
                    {
                        // Soft backlit subsurface translucency through sunset blades.
                        float3 V = normalize(gEyePos - input.wpos);
                        float sss = pow(saturate(dot(-V, L) * 0.5 + 0.5), 2.0) * (0.35 + 0.65 * tipMask);
                        col += baseCol * dirCol * (sss * 0.07 * expScale * userMult);
                    }
                    // Luminance-preserving Reinhard shoulder keeps real grass hue/saturation in bright sun.
                    float lum = dot(col, float3(0.2126, 0.7152, 0.0722));
                    col *= 1.0 / (1.0 + lum * 0.55);
                    // Blend smoothly into live atmospheric mist so river-distance blades never cut black over fog/rain.
                    col = lerp(col, liveFogCol, fogFactor * fogBlend * lerp(0.45, 0.92, weatherGloom));
                }
                else
                {
                    // Tier 2 (Far): blend gently into slightly dimmed sky ambient so distant grass never brightens in fog/rain.
                    float3 L = normalize(cs_DirLightDirection.xyz + float3(0.0, 0.0, 0.0001));
                    float ndl = saturate(dot(baseN, L) * 0.35 + 0.65);
                    float3 dirLight = amb + dirCol * (0.35 * ndl + 0.08);
                    float3 skyAmbLight = amb * 0.96;
                    float3 farLight = lerp(dirLight, skyAmbLight, saturate(fogFactor * 0.65 * fogBlend));
                    col = baseCol * farLight * expScale * 0.30 * tierMult;
                    float lum = dot(col, float3(0.2126, 0.7152, 0.0722));
                    col *= 1.0 / (1.0 + lum * 0.55);
                    // Match live FO4CS sky/fog color at the far ridge so clumps never float as dark ink splatters over blue mist.
                    col = lerp(col, liveFogCol, fogFactor * fogBlend * lerp(0.70, 0.96, weatherGloom));
                }
            }
            else
            {
                float hdrScale = lerp(0.85, 0.22, isLinearHDR) * tierMult;
                col = baseCol * hdrScale * tipShade * ambient * sunTint;
                col = lerp(col, fogLinear * lerp(1.0, 0.14, isLinearHDR) * ambient * sunTint * tierMult, fogFactor * fogBlend);
            }
        }
        else
        {
            // Vanilla / ENB fallback: analytical time-of-day sun tint + user fHdrBrightness slider.
            float hdrScale = lerp(0.85, 0.22, isLinearHDR) * tierMult;
            col = baseCol * hdrScale * (isNear || isMid ? lerp(0.50, 1.0, tipMask) : tipShade) * ambient * sunTint;
            col = lerp(col, fogLinear * lerp(1.0, 0.14, isLinearHDR) * ambient * sunTint * tierMult, fogFactor * fogBlend);
        }
        // Subtle, neutral-warm Pip-Boy flashlight bounce (Tier 0 Near only) so dead brown grass stays brown!
        if (isNear && gBackend.z > 0.5 && pipScale > 0.001 && input.dist < 650.0)
        {
            float pipFalloff = saturate(1.0 - input.dist / 650.0);
            pipFalloff = pipFalloff * pipFalloff;
            col += baseCol * float3(0.82, 0.94, 0.84) * (pipFalloff * pipScale * max(userMult, 0.25));
        }
        // Smooth full horizon dissolve so far clumps never pop before fading into haze.
        return float4(col, alpha * (1.0 - fogFactor * fogBlend * 0.95));
    }

    // Fallback tapered blade mask if NIF/DDS didn't load
    float halfWidth = lerp(0.46, 0.05, input.uv.y);
    float d = abs(input.uv.x - 0.5);
    float mask = step(d, halfWidth) * input.fade;
    if (mask < 0.08)
        discard;

    float3 col = gTint.rgb * tipShade * ambient;
    col = lerp(col, fogCol, fogFactor * 0.62);
    return float4(col, mask * 0.85 * lerp(1.0, 0.72, fogFactor));
}
)";

	struct StateGuard
	{
		ID3D11DeviceContext* ctx = nullptr;
		ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
		ID3D11DepthStencilView* dsv = nullptr;
		D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
		UINT numViewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
		ID3D11BlendState* blend = nullptr;
		float blendFactor[4]{};
		UINT sampleMask = 0xFFFFFFFF;
		ID3D11DepthStencilState* depth = nullptr;
		UINT stencilRef = 0;
		ID3D11RasterizerState* raster = nullptr;
		ID3D11InputLayout* layout = nullptr;
		D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
		ID3D11VertexShader* vs = nullptr;
		ID3D11PixelShader* ps = nullptr;
		ID3D11Buffer* vsCB = nullptr;
		ID3D11Buffer* psCB = nullptr;
		ID3D11Buffer* psCB5 = nullptr;
		ID3D11ShaderResourceView* psSRV[3]{};
		ID3D11SamplerState* psSamp[2]{};
		ID3D11Buffer* vb[2]{};
		UINT vbStrides[2]{};
		UINT vbOffsets[2]{};
		ID3D11Buffer* ib = nullptr;
		DXGI_FORMAT ibFmt = DXGI_FORMAT_UNKNOWN;
		UINT ibOffset = 0;

		explicit StateGuard(ID3D11DeviceContext* a_ctx) : ctx(a_ctx)
		{
			if (!ctx) return;
			ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv);
			ctx->RSGetViewports(&numViewports, viewports);
			ctx->OMGetBlendState(&blend, blendFactor, &sampleMask);
			ctx->OMGetDepthStencilState(&depth, &stencilRef);
			ctx->RSGetState(&raster);
			ctx->IAGetInputLayout(&layout);
			ctx->IAGetPrimitiveTopology(&topology);
			ctx->VSGetShader(&vs, nullptr, nullptr);
			ctx->PSGetShader(&ps, nullptr, nullptr);
			ctx->VSGetConstantBuffers(0, 1, &vsCB);
			ctx->PSGetConstantBuffers(0, 1, &psCB);
			ctx->PSGetConstantBuffers(5, 1, &psCB5);
			ctx->PSGetShaderResources(0, 3, psSRV);
			ctx->PSGetSamplers(0, 2, psSamp);
			ctx->IAGetVertexBuffers(0, 2, vb, vbStrides, vbOffsets);
			ctx->IAGetIndexBuffer(&ib, &ibFmt, &ibOffset);
		}

		~StateGuard()
		{
			if (!ctx) return;
			ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, dsv);
			ctx->RSSetViewports(numViewports, viewports);
			ctx->OMSetBlendState(blend, blendFactor, sampleMask);
			ctx->OMSetDepthStencilState(depth, stencilRef);
			ctx->RSSetState(raster);
			ctx->IASetInputLayout(layout);
			ctx->IASetPrimitiveTopology(topology);
			ctx->VSSetShader(vs, nullptr, 0);
			ctx->PSSetShader(ps, nullptr, 0);
			ctx->VSSetConstantBuffers(0, 1, &vsCB);
			ctx->PSSetConstantBuffers(0, 1, &psCB);
			ctx->PSSetConstantBuffers(5, 1, &psCB5);
			ctx->PSSetShaderResources(0, 3, psSRV);
			ctx->PSSetSamplers(0, 2, psSamp);
			ctx->IASetVertexBuffers(0, 2, vb, vbStrides, vbOffsets);
			ctx->IASetIndexBuffer(ib, ibFmt, ibOffset);

			for (auto* p : rtv) if (p) p->Release();
			if (dsv) dsv->Release();
			if (blend) blend->Release();
			if (depth) depth->Release();
			if (raster) raster->Release();
			if (layout) layout->Release();
			if (vs) vs->Release();
			if (ps) ps->Release();
			if (vsCB) vsCB->Release();
			if (psCB) psCB->Release();
			if (psCB5) psCB5->Release();
			for (auto* p : psSRV) if (p) p->Release();
			for (auto* p : psSamp) if (p) p->Release();
			for (auto* p : vb) if (p) p->Release();
			if (ib) ib->Release();
		}
	};

	class Renderer
	{
	public:
		static Renderer& GetSingleton()
		{
			static Renderer s;
			return s;
		}

		void Install(Config* a_cfg)
		{
			cfg_ = a_cfg;
			if (!cfg_ || !cfg_->distantEnabled || !cfg_->distantRenderEnabled) {
				REX::INFO("SGC [Renderer]: standalone D3D11 pass disabled (RenderEnabled=0)"sv);
				return;
			}
			if (hookInstalled_.load(std::memory_order_acquire)) {
				return;
			}
			auto* rd = RE::BSGraphics::RendererData::GetSingleton();
			if (!rd || !rd->renderWindow[0].swapChain) {
				REX::WARN("SGC [Renderer]: RendererData/swapChain unavailable; deferring hook"sv);
				return;
			}
			auto** vtbl = *reinterpret_cast<void***>(rd->renderWindow[0].swapChain);
			if (!vtbl || !vtbl[8]) {
				REX::WARN("SGC [Renderer]: invalid swapChain vtable"sv);
				return;
			}
			DWORD oldProt = 0;
			if (!VirtualProtect(&vtbl[8], sizeof(void*), PAGE_READWRITE, &oldProt)) {
				REX::WARN("SGC [Renderer]: VirtualProtect failed on swapChain::Present"sv);
				return;
			}
			realPresent_ = reinterpret_cast<Present_t>(vtbl[8]);
			vtbl[8] = reinterpret_cast<void*>(&HookedPresent);
			VirtualProtect(&vtbl[8], sizeof(void*), oldProt, &oldProt);

			if (rd->context) {
				auto** cvtbl = *reinterpret_cast<void***>(rd->context);
				if (cvtbl && cvtbl[33]) {
					DWORD oldCProt = 0;
					if (VirtualProtect(&cvtbl[33], sizeof(void*), PAGE_READWRITE, &oldCProt)) {
						realOMSetRT_ = reinterpret_cast<OMSetRT_t>(cvtbl[33]);
						cvtbl[33] = reinterpret_cast<void*>(&HookedOMSetRT);
						VirtualProtect(&cvtbl[33], sizeof(void*), oldCProt, &oldCProt);
						REX::INFO("SGC [Renderer]: hooked ID3D11DeviceContext::OMSetRenderTargets (slot 33) for pre-forward pass trace"sv);
					}
				}
			}

			hookInstalled_.store(true, std::memory_order_release);
			REX::INFO("SGC [Renderer]: hooked IDXGISwapChain::Present (Stage 1A D3D11 instanced grass LOD, depthIdx={}, maxInst={})"sv,
				cfg_->distantDepthTargetIdx, cfg_->distantMaxInstances);
		}

	private:
		static int ResolveRTIndex(RE::BSGraphics::RendererData* a_rd, ID3D11RenderTargetView* a_rtv)
		{
			if (!a_rtv || !a_rd) return -1;
			if (a_rtv == a_rd->renderWindow[0].swapChainRenderTarget.rtView) return -2;
			for (int i = 0; i < 65; ++i) {
				if (a_rd->renderTargets[i].rtView == a_rtv) return i;
			}
			return -99;
		}

		static const char* DsvKindStr(RE::BSGraphics::RendererData* a_rd, int a_depthIdx, ID3D11DepthStencilView* a_dsv)
		{
			if (!a_dsv) return "null";
			if (a_rd && a_depthIdx >= 0 && a_depthIdx < 13) {
				const auto& dt = a_rd->depthStencilTargets[a_depthIdx];
				if (a_dsv == dt.dsView[0]) return "RW";
				if (a_dsv == dt.dsViewReadOnlyDepth[0]) return "RO";
			}
			return "other";
		}

		static void STDMETHODCALLTYPE HookedOMSetRT(
			ID3D11DeviceContext* a_ctx,
			UINT a_numViews,
			ID3D11RenderTargetView* const* a_ppRTVs,
			ID3D11DepthStencilView* a_pDSV)
		{
			auto& self = GetSingleton();

			// One-shot full RT transition trace after sawRt10RW_ on the first live frame so we can see
			// exact UnifiedWater / WaterEffects / composite / post-process pass order in SeasonGrassCache.log!
			if (!self.inDraw_ && self.traceActive_ && self.sawRt10RW_ && self.traceCount_ < 48) {
				auto* rd = RE::BSGraphics::RendererData::GetSingleton();
				ID3D11RenderTargetView* r0 = (a_numViews >= 1 && a_ppRTVs) ? a_ppRTVs[0] : nullptr;
				const int rtIdx = ResolveRTIndex(rd, r0);
				const char* dsvKind = DsvKindStr(rd, self.resolvedDepthIdx_, a_pDSV);
				REX::INFO("SGC [RTTrace]: #{} (rt10Seq={}) -> numRTV={} rt0={} dsv={} drew={}"sv,
					self.traceCount_, self.rt10BindSeq_, a_numViews, rtIdx, dsvKind, self.drewThisFrame_);
				++self.traceCount_;
			}

			// Option A (default, targetBind <= 0): draw on exit of rt0=10 AFTER the forward-transparent RO phase
			// (sawRt10RO_ == true). [RTTrace] proved:
			//   - binds 1..56 are rt0=10 RW + numRTV=8 MRT composite (old !stillOnRt10 fired here, BEFORE water!)
			//   - binds 57..188 are rt0=10 numRTV=1 dsv=RO (BSWaterShader + UnifiedWater + rain + fog!)
			// Waiting until sawRt10RO_ finishes and switches away from rt0=10 guarantees 0 water ribbons,
			// 0 bind-count strobe, and draws strictly before display copy!
			if (!self.inDraw_ && !self.drewThisFrame_ && self.sawRt10RO_ &&
				self.resolvedDepthIdx_ >= 0 && self.resolvedDepthIdx_ < 13 &&
				self.lastRt10RTV_ && self.lastRt10DSV_) {
				bool inVats = false;
				if (auto* ui = RE::UI::GetSingleton()) {
					inVats = ui->GetMenuOpen("VATSMenu");
				}
				if (inVats) {
					self.vatsCooldownFrames_ = 2;
				} else if (self.vatsCooldownFrames_ > 0) {
					--self.vatsCooldownFrames_;
				} else {
					const int targetBind = self.cfg_ ? self.cfg_->distantPassBind : 0;
					if (targetBind <= 0) {
						auto* rd = RE::BSGraphics::RendererData::GetSingleton();
						const bool stillOnRt10 = (rd && rd->renderTargets[10].rtView &&
							a_numViews == 1 && a_ppRTVs && a_ppRTVs[0] == rd->renderTargets[10].rtView);
						if (!stillOnRt10) {
							ID3D11RenderTargetView* nextR0 = (a_numViews >= 1 && a_ppRTVs) ? a_ppRTVs[0] : nullptr;
							self.lastExitRT_ = ResolveRTIndex(rd, nextR0);
							self.lastExitDsv_ = DsvKindStr(rd, self.resolvedDepthIdx_, a_pDSV);
							self.lastExitBindSeq_ = self.rt10BindSeq_;
							self.inDraw_ = true;
							const bool drew = self.RenderFrame(nullptr, self.lastRt10RTV_, self.lastRt10DSV_,
								static_cast<UINT>(self.depthW_), static_cast<UINT>(self.depthH_), true);
							self.inDraw_ = false;
							if (drew) {
								self.drewThisFrame_ = true;
								++self.fallbackDraws_;
								if (!self.traceDone_ && !self.traceActive_) {
									self.traceActive_ = true;
									self.traceCount_ = 0;
									REX::INFO("SGC [RTTrace]: starting one-shot post-exit trace (exitAtBind={}, nextRT={}, nextDsv={})"sv,
										self.lastExitBindSeq_, self.lastExitRT_, self.lastExitDsv_);
								}
							}
						}
					}
				}
			}

			self.realOMSetRT_(a_ctx, a_numViews, a_ppRTVs, a_pDSV);

			if (self.inDraw_ || self.resolvedDepthIdx_ < 0 || self.resolvedDepthIdx_ >= 13) {
				return;
			}
			if (a_numViews != 1 || !a_ppRTVs || !a_ppRTVs[0] || !a_pDSV) {
				return;
			}
			auto* rd = RE::BSGraphics::RendererData::GetSingleton();
			if (!rd || !rd->renderTargets[10].rtView) {
				return;
			}
			const auto& dt = rd->depthStencilTargets[self.resolvedDepthIdx_];
			if (a_ppRTVs[0] != rd->renderTargets[10].rtView) {
				return;
			}
			const bool isRW = (a_pDSV == dt.dsView[0]);
			const bool isRO = (a_pDSV == dt.dsViewReadOnlyDepth[0]);
			if (!isRW && !isRO) {
				return;
			}
			++self.rt10BindSeq_;
			if (isRW) {
				self.sawRt10RW_ = true;
				self.lastRt10RTV_ = a_ppRTVs[0];
				self.lastRt10DSV_ = dt.dsViewReadOnlyDepth[0] ? dt.dsViewReadOnlyDepth[0] : a_pDSV;
			}
			if (isRO && self.sawRt10RW_) {
				self.sawRt10RO_ = true;
				self.lastRt10RTV_ = a_ppRTVs[0];
				self.lastRt10DSV_ = a_pDSV;
			}
			const int targetBind = self.cfg_ ? self.cfg_->distantPassBind : 0;
			// Option A (default, targetBind <= 0): draw on exit of rt0=10 (post-water, pre-postprocess/tonemap)
			// so overhanging grass never gets refracted into the riverbed by the water shader!
			const bool match = !self.drewThisFrame_ && (targetBind > 0) && (self.rt10BindSeq_ == targetBind);
			if (match) {
				self.inDraw_ = true;
				// If target bind used RW DSV, still bind RO DSV so DepthWriteMask=ZERO stays safe.
				ID3D11DepthStencilView* dsvToUse = dt.dsViewReadOnlyDepth[0] ? dt.dsViewReadOnlyDepth[0] : a_pDSV;
				const bool drew = self.RenderFrame(nullptr, a_ppRTVs[0], dsvToUse, static_cast<UINT>(self.depthW_), static_cast<UINT>(self.depthH_), true);
				self.inDraw_ = false;
				if (drew) {
					self.drewThisFrame_ = true;
				}
			}
		}

		static HRESULT STDMETHODCALLTYPE HookedPresent(IDXGISwapChain* a_sc, UINT a_sync, UINT a_flags)
		{
			auto& self = GetSingleton();
			if (self.depthProbed_ && !self.drewThisFrame_ && self.cfg_ && self.cfg_->distantEnabled && self.cfg_->distantRenderEnabled) {
				++self.missedFrames_;
				self.lastMissBinds_ = self.rt10BindSeq_;
				self.lastMissSawRW_ = self.sawRt10RW_;
				const auto now = std::chrono::steady_clock::now();
				if (now - self.lastMissLog_ >= std::chrono::seconds(2)) {
					self.lastMissLog_ = now;
					REX::WARN("SGC [Renderer]: skipped {} frame(s) (last: rt10Binds={}, sawRW={}, reason='{}', fallbackDraws={})"sv,
						self.missedFrames_, self.lastMissBinds_, self.lastMissSawRW_, self.lastSkipReason_, self.fallbackDraws_);
					self.missedFrames_ = 0;
				}
			}
			if (self.traceActive_) {
				REX::INFO("SGC [RTTrace]: end-of-frame Present() (total rt10Binds={}, traceLines={}, drew={})"sv,
					self.rt10BindSeq_, self.traceCount_, self.drewThisFrame_);
				self.traceActive_ = false;
				self.traceDone_ = true;
			}
			self.lastFrameRt10Binds_ = self.rt10BindSeq_;
			self.drewThisFrame_ = false;
			self.sawRt10RW_ = false;
			self.sawRt10RO_ = false;
			self.rt10BindSeq_ = 0;
			self.lastRt10RTV_ = nullptr;
			self.lastRt10DSV_ = nullptr;
			self.lastSkipReason_ = "noMatch";
			if (!self.depthProbed_) {
				self.RenderFrame(a_sc, nullptr, nullptr, 0, 0, false);
			}
			return self.realPresent_(a_sc, a_sync, a_flags);
		}

		bool EnsureResources(ID3D11Device* a_dev)
		{
			if (resourcesReady_) {
				return true;
			}
			ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
			HRESULT hr = D3DCompile(kGrassHLSL, std::strlen(kGrassHLSL), "SGCGrass.hlsl", nullptr, nullptr, "VSMain", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsBlob, &errBlob);
			if (FAILED(hr)) {
				REX::ERROR("SGC [Renderer]: VS compile failed: {}"sv, errBlob ? static_cast<const char*>(errBlob->GetBufferPointer()) : "unknown");
				return false;
			}
			hr = D3DCompile(kGrassHLSL, std::strlen(kGrassHLSL), "SGCGrass.hlsl", nullptr, nullptr, "PSMain", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psBlob, &errBlob);
			if (FAILED(hr)) {
				REX::ERROR("SGC [Renderer]: PS compile failed: {}"sv, errBlob ? static_cast<const char*>(errBlob->GetBufferPointer()) : "unknown");
				return false;
			}
			if (FAILED(a_dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs_)) ||
				FAILED(a_dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps_))) {
				REX::ERROR("SGC [Renderer]: CreateVertexShader/CreatePixelShader failed"sv);
				return false;
			}

			const D3D11_INPUT_ELEMENT_DESC layout[] = {
				{ "POSITION",  0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0 },
				{ "TEXCOORD",  0, DXGI_FORMAT_R32G32_FLOAT,       0, 12, D3D11_INPUT_PER_VERTEX_DATA,   0 },
				{ "NORMAL",    0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 20, D3D11_INPUT_PER_VERTEX_DATA,   0 },
				{ "COLOR",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA,   0 },
				{ "TANGENT",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 48, D3D11_INPUT_PER_VERTEX_DATA,   0 },
				{ "INSTANCE",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D11_INPUT_PER_INSTANCE_DATA, 1 },
				{ "INSTANCE",  1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
				{ "INSTANCE",  2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
				{ "INSTANCE",  3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
			};
			if (FAILED(a_dev->CreateInputLayout(layout, static_cast<UINT>(std::size(layout)), vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &inputLayout_))) {
				REX::ERROR("SGC [Renderer]: CreateInputLayout failed"sv);
				return false;
			}

			// 3 intersecting angled cards forming a lush grass tuft stand-in (Stage 1A).
			constexpr float w = 26.0f;
			constexpr float h = 48.0f;
			std::vector<TuftVertex> verts;
			std::vector<std::uint16_t> inds;
			for (int i = 0; i < 3; ++i) {
				const float ang = static_cast<float>(i) * (3.14159265f / 3.0f);
				const float dx = std::cos(ang) * w;
				const float dy = std::sin(ang) * w;
				const std::uint16_t base = static_cast<std::uint16_t>(verts.size());
				verts.push_back({ { -dx, -dy, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f } });
				verts.push_back({ {  dx,  dy, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f } });
				verts.push_back({ { -dx, -dy, h    }, { 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f } });
				verts.push_back({ {  dx,  dy, h    }, { 1.0f, 1.0f }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f } });
				inds.push_back(base + 0); inds.push_back(base + 1); inds.push_back(base + 2);
				inds.push_back(base + 1); inds.push_back(base + 3); inds.push_back(base + 2);
			}
			tuftIndexCount_ = static_cast<UINT>(inds.size());

			D3D11_BUFFER_DESC vbd{};
			vbd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(TuftVertex));
			vbd.Usage = D3D11_USAGE_IMMUTABLE;
			vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			D3D11_SUBRESOURCE_DATA vsd{ verts.data(), 0, 0 };
			if (FAILED(a_dev->CreateBuffer(&vbd, &vsd, &tuftVB_))) return false;

			D3D11_BUFFER_DESC ibd{};
			ibd.ByteWidth = static_cast<UINT>(inds.size() * sizeof(std::uint16_t));
			ibd.Usage = D3D11_USAGE_IMMUTABLE;
			ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
			D3D11_SUBRESOURCE_DATA isd{ inds.data(), 0, 0 };
			if (FAILED(a_dev->CreateBuffer(&ibd, &isd, &tuftIB_))) return false;

			D3D11_BUFFER_DESC cbd{};
			cbd.ByteWidth = sizeof(FrameCB);
			cbd.Usage = D3D11_USAGE_DYNAMIC;
			cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			if (FAILED(a_dev->CreateBuffer(&cbd, nullptr, &frameCB_))) return false;

			D3D11_RASTERIZER_DESC rsd{};
			rsd.FillMode = D3D11_FILL_SOLID;
			rsd.CullMode = D3D11_CULL_NONE;
			rsd.DepthClipEnable = TRUE;
			if (FAILED(a_dev->CreateRasterizerState(&rsd, &rasterState_))) return false;

			D3D11_DEPTH_STENCIL_DESC dsd{};
			dsd.DepthEnable = TRUE;
			dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
			dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
			if (FAILED(a_dev->CreateDepthStencilState(&dsd, &depthState_))) return false;

			D3D11_BLEND_DESC bld{};
			bld.RenderTarget[0].BlendEnable = TRUE;
			bld.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
			bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			bld.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
			bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
			bld.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			if (FAILED(a_dev->CreateBlendState(&bld, &blendState_))) return false;

			D3D11_SAMPLER_DESC sd{};
			sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
			sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
			sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
			sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
			sd.MaxLOD = D3D11_FLOAT32_MAX;
			if (FAILED(a_dev->CreateSamplerState(&sd, &depthSampler_))) return false;

			D3D11_SAMPLER_DESC cd{};
			cd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
			cd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
			cd.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
			cd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
			cd.MaxLOD = D3D11_FLOAT32_MAX;
			if (FAILED(a_dev->CreateSamplerState(&cd, &colorSampler_))) return false;

			startTime_ = std::chrono::steady_clock::now();
			resourcesReady_ = true;
			REX::INFO("SGC [Renderer]: D3D11 Stage 1A resources compiled & ready"sv);
			return true;
		}

		bool EnsureInstanceCapacity(ID3D11Device* a_dev, std::size_t a_count)
		{
			if (a_count <= instanceCap_ && instanceVB_) {
				return true;
			}
			const std::size_t newCap = std::max<std::size_t>(a_count, std::max<std::size_t>(16384, instanceCap_ * 2));
			D3D11_BUFFER_DESC desc{};
			desc.ByteWidth = static_cast<UINT>(newCap * sizeof(GpuInstance));
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			ComPtr<ID3D11Buffer> buf;
			if (FAILED(a_dev->CreateBuffer(&desc, nullptr, &buf))) {
				return false;
			}
			instanceVB_ = std::move(buf);
			instanceCap_ = newCap;
			return true;
		}

		static RE::NiCamera* FindNiCamera(RE::NiAVObject* a_node)
		{
			if (!a_node) return nullptr;
			if (const auto* rtti = a_node->GetRTTI()) {
				if (rtti->name && std::strcmp(rtti->name, "NiCamera") == 0) {
					return static_cast<RE::NiCamera*>(a_node);
				}
			}
			if (auto* node = a_node->IsNode()) {
				for (auto& child : node->children) {
					if (auto* found = FindNiCamera(child.get())) {
						return found;
					}
				}
			}
			return nullptr;
		}

		static void BuildViewProj(const RE::NiCamera* a_cam, float a_out[16]) noexcept
		{
			// Creation Engine's NiCamera::worldToCam already holds the combined view-projection matrix.
			const auto& w2c = a_cam->worldToCam;
			for (int row = 0; row < 4; ++row) {
				for (int col = 0; col < 4; ++col) {
					a_out[row * 4 + col] = w2c[row][col];
				}
			}
		}

		void SetSeasonTint(FrameCB& a_cb) const
		{
			switch (SeasonRouter::g_activeSeason.load(std::memory_order_relaxed)) {
			case 0:  // Winter
				a_cb.tint[0] = 0.56f; a_cb.tint[1] = 0.58f; a_cb.tint[2] = 0.54f; break;
			case 1:  // Spring
				a_cb.tint[0] = 0.36f; a_cb.tint[1] = 0.56f; a_cb.tint[2] = 0.24f; break;
			case 2:  // Summer
				a_cb.tint[0] = 0.34f; a_cb.tint[1] = 0.54f; a_cb.tint[2] = 0.20f; break;
			case 3:  // Autumn
			default:
				a_cb.tint[0] = 0.54f; a_cb.tint[1] = 0.44f; a_cb.tint[2] = 0.22f; break;
			}
			a_cb.tint[3] = 1.0f;
		}

		bool RenderFrame(
			IDXGISwapChain* a_sc,
			ID3D11RenderTargetView* a_overrideRTV,
			ID3D11DepthStencilView* a_overrideDSV,
			UINT a_overrideW,
			UINT a_overrideH,
			bool a_hardwareDepth)
		{
			if (!cfg_ || !cfg_->distantEnabled || !cfg_->distantRenderEnabled) {
				lastSkipReason_ = "disabled";
				return false;
			}
			auto* rd = RE::BSGraphics::RendererData::GetSingleton();
			if (!rd || !rd->device || !rd->context || (!a_sc && !a_overrideRTV)) {
				lastSkipReason_ = "noDevice";
				return false;
			}
			// Only skip fullscreen/separate-scene non-world menus (keep grass visible behind PauseMenu, Pip-Boy, Console, DMUI, and outdoor VATS!).
			if (auto* ui = RE::UI::GetSingleton()) {
				if (ui->GetMenuOpen("MainMenu") ||
					ui->GetMenuOpen("LoadingMenu") ||
					ui->GetMenuOpen("FaderMenu") ||
					ui->GetMenuOpen("LockpickingMenu")) {
					lastSkipReason_ = "menu";
					return false;
				}
			}
			// Use the exact NiCamera Fallout 4 uses to render DST[3] and rt0=10 (avoids pitch/FOV mismatch!).
			RE::NiCamera* niCam = RE::Main::WorldRootCamera();
			if (!niCam) {
				auto* pcam = RE::PlayerCamera::GetSingleton();
				if (!pcam || !pcam->cameraRoot) {
					lastSkipReason_ = "noCam";
					return false;
				}
				niCam = FindNiCamera(pcam->cameraRoot.get());
				if (!niCam) {
					lastSkipReason_ = "noCam";
					return false;
				}
			}
			if (!EnsureResources(rd->device)) {
				lastSkipReason_ = "noRes";
				return false;
			}

			const auto eye = niCam->world.translate;

			// Rebuild CPU snapshot & upload 16MB instance VB ONLY when dirty (moved > 128u, cell/season change, or MCM change).
			// Standing still or rotating the camera costs 0.00ms CPU and 0 PCIe bytes!
			const std::uint64_t snapVer = DistantGrass::RingManager::GetSingleton().GetSnapshotVersion();
			const float dxMove = eye.x - lastSnapEye_.x;
			const float dyMove = eye.y - lastSnapEye_.y;
			const bool moved = (dxMove * dxMove + dyMove * dyMove) > (128.0f * 128.0f);
			const bool paramsChanged =
				(snapVer != lastSnapVer_) ||
				(cfg_->distantFadeStart != lastSnapFadeStart_) ||
				(cfg_->distantMaxDist != lastSnapMaxDist_) ||
				(cfg_->distantNearFadeStart != lastSnapNearStart_) ||
				(cfg_->distantNearFadeEnd != lastSnapNearEnd_) ||
				(cfg_->distantMaxInstances != lastSnapMaxInst_) ||
				(cfg_->grassDensity != lastSnapDensity_);
			const bool needRebuild = cachedRanges_.empty() || !instanceVB_ || moved || paramsChanged;

			if (needRebuild) {
				DistantGrass::RingManager::GetSingleton().BuildDrawSnapshot(
					eye, cfg_->distantFadeStart, cfg_->distantMaxDist, batches_,
					cfg_->distantNearFadeStart, cfg_->distantNearFadeEnd, cfg_->distantMaxInstances);
				if (batches_.empty()) {
					cachedRanges_.clear();
					lastSkipReason_ = "emptyBatches";
					return false;
				}
				gpuInstances_.clear();
				cachedRanges_.clear();
				cachedRanges_.reserve(batches_.size());

				for (const auto& b : batches_) {
					if (gpuInstances_.size() >= cfg_->distantMaxInstances) {
						break;
					}
					const std::size_t start = gpuInstances_.size();
					for (const auto& di : b.instances) {
						if (gpuInstances_.size() >= cfg_->distantMaxInstances) {
							break;
						}
						GpuInstance gi{};
						std::memcpy(gi.row0, &di.mat3x4[0], sizeof(float) * 4);
						std::memcpy(gi.row1, &di.mat3x4[4], sizeof(float) * 4);
						std::memcpy(gi.row2, &di.mat3x4[8], sizeof(float) * 4);
						gi.meta[0] = di.scale;
						gi.meta[1] = di.fade;
						gpuInstances_.push_back(gi);
					}
					const std::size_t cnt = gpuInstances_.size() - start;
					if (cnt > 0) {
						cachedRanges_.push_back({ start, cnt, meshCache_.GetOrLoad(rd->device, b.nifPath) });
					}
				}
				if (gpuInstances_.empty() || !EnsureInstanceCapacity(rd->device, gpuInstances_.size())) {
					cachedRanges_.clear();
					lastSkipReason_ = "noInstCap";
					return false;
				}
				lastSnapEye_ = eye;
				lastSnapVer_ = snapVer;
				lastSnapFadeStart_ = cfg_->distantFadeStart;
				lastSnapMaxDist_ = cfg_->distantMaxDist;
				lastSnapNearStart_ = cfg_->distantNearFadeStart;
				lastSnapNearEnd_ = cfg_->distantNearFadeEnd;
				lastSnapMaxInst_ = cfg_->distantMaxInstances;
				lastSnapDensity_ = cfg_->grassDensity;
				instanceVBDirty_ = true;
			}
			if (cachedRanges_.empty() || gpuInstances_.empty()) {
				lastSkipReason_ = "emptyCache";
				return false;
			}

			ID3D11DeviceContext* ctx = rd->context;
			StateGuard guard(ctx);

			ID3D11RenderTargetView* backRTV = a_overrideRTV ? a_overrideRTV : rd->renderWindow[0].swapChainRenderTarget.rtView;
			if (!backRTV) {
				lastSkipReason_ = "noRTV";
				return false;
			}
			const float targetW = a_overrideW > 0 ? static_cast<float>(a_overrideW) : static_cast<float>(rd->renderWindow[0].windowWidth);
			const float targetH = a_overrideH > 0 ? static_cast<float>(a_overrideH) : static_cast<float>(rd->renderWindow[0].windowHeight);
			ID3D11ShaderResourceView* depthSRV = nullptr;
			ID3D11DepthStencilView* depthDSV = nullptr;
			++frameCounter_;
			// Probe on frame 1 (retrying every 10 frames only if DST[3] is not yet live) to cut post-load pop-in.
			if (!depthProbed_ && (frameCounter_ == 1 || (frameCounter_ % 10) == 0)) {
			// Only mark depthProbed_ when we actually found a live scene depth buffer (avoids 2s startup delay).
				const int sw = rd->renderWindow[0].windowWidth;
				const int sh = rd->renderWindow[0].windowHeight;
				int bestIdx = -1;
				UINT bestArea = 0;
				bool bestLive = false;
				for (int i = 0; i < 13; ++i) {
					const auto& dt = rd->depthStencilTargets[i];
					if (!dt.texture) {
						continue;
					}
					D3D11_TEXTURE2D_DESC td{};
					dt.texture->GetDesc(&td);
					const bool hasRO = dt.dsViewReadOnlyDepth[0] != nullptr;
					const bool hasSRV = dt.srViewDepth != nullptr;
					float centerDepth = -1.0f;
					if (hasSRV && td.Format == DXGI_FORMAT_R24G8_TYPELESS) {
						D3D11_TEXTURE2D_DESC sd{};
						sd.Width = td.Width; sd.Height = td.Height; sd.MipLevels = 1; sd.ArraySize = 1;
						sd.Format = td.Format; sd.SampleDesc.Count = 1;
						sd.Usage = D3D11_USAGE_STAGING; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
						ComPtr<ID3D11Texture2D> staging;
						if (SUCCEEDED(rd->device->CreateTexture2D(&sd, nullptr, &staging))) {
							rd->context->CopyResource(staging.Get(), dt.texture);
							D3D11_MAPPED_SUBRESOURCE ms{};
							if (SUCCEEDED(rd->context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &ms))) {
								const auto* row = static_cast<const std::uint8_t*>(ms.pData) + static_cast<std::size_t>(td.Height / 2) * ms.RowPitch;
								std::uint32_t raw = 0;
								std::memcpy(&raw, row + static_cast<std::size_t>(td.Width / 2) * 4u, 4);
								centerDepth = static_cast<float>(raw & 0x00FFFFFFu) / static_cast<float>(0x00FFFFFFu);
								rd->context->Unmap(staging.Get(), 0);
							}
						}
					}
					REX::INFO("SGC [Renderer]: DST[{}] {}x{} fmt={} hasRO={} hasSRV={} centerZ={:.5f}"sv,
						i, td.Width, td.Height, static_cast<int>(td.Format), hasRO, hasSRV, centerDepth);
					const UINT area = td.Width * td.Height;
					const bool live = (centerDepth > 0.0001f && centerDepth < 0.99999f);
					if (hasSRV && td.Format == DXGI_FORMAT_R24G8_TYPELESS) {
						const bool better = (live && !bestLive) || (live == bestLive && area > bestArea);
						if (better) {
							bestArea = area;
							bestIdx = i;
							bestLive = live;
							depthW_ = static_cast<float>(td.Width);
							depthH_ = static_cast<float>(td.Height);
							depthSameRes_ = (static_cast<int>(td.Width) == sw && static_cast<int>(td.Height) == sh);
						}
					}
				}
				if (bestIdx >= 0 && bestLive) {
					depthProbed_ = true;
					resolvedDepthIdx_ = bestIdx;
					D3D11_SHADER_RESOURCE_VIEW_DESC sdInfo{};
					if (rd->depthStencilTargets[bestIdx].srViewDepth) {
						rd->depthStencilTargets[bestIdx].srViewDepth->GetDesc(&sdInfo);
					}
					REX::INFO("SGC [Renderer]: auto-selected DST[{}] ({:.0f}x{:.0f}, srvFmt={}, live={}, sameRes={}, win={}x{})"sv,
						bestIdx, depthW_, depthH_, static_cast<int>(sdInfo.Format), bestLive, depthSameRes_, sw, sh);
				} else {
					REX::WARN("SGC [Renderer]: no R24G8_TYPELESS depth SRV found for {}x{}"sv, sw, sh);
				}
			}
			const int dIdx = (resolvedDepthIdx_ >= 0) ? resolvedDepthIdx_ : cfg_->distantDepthTargetIdx;
			if (a_hardwareDepth && a_overrideDSV) {
				depthDSV = a_overrideDSV;
				depthSRV = nullptr;
			} else if (dIdx >= 0 && dIdx < 13) {
				const auto& dt = rd->depthStencilTargets[dIdx];
				if (depthSameRes_ && dt.dsViewReadOnlyDepth[0]) {
					depthDSV = dt.dsViewReadOnlyDepth[0];
				} else if (dt.srViewDepth) {
					depthSRV = dt.srViewDepth;
				}
			}

			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (instanceVBDirty_) {
				if (SUCCEEDED(ctx->Map(instanceVB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
					std::memcpy(mapped.pData, gpuInstances_.data(), gpuInstances_.size() * sizeof(GpuInstance));
					ctx->Unmap(instanceVB_.Get(), 0);
					instanceVBDirty_ = false;
				} else {
					lastSkipReason_ = "vbMapFail";
					return false;
				}
			}

			FrameCB cb{};
			BuildViewProj(niCam, cb.viewProj);
			cb.eyePos[0] = eye.x; cb.eyePos[1] = eye.y; cb.eyePos[2] = eye.z;
			cb.time = std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime_).count();
			SetSeasonTint(cb);
			cb.screenInfo[0] = targetW;
			cb.screenInfo[1] = targetH;
			cb.screenInfo[2] = depthSRV ? 1.0f : 0.0f;
			if (!depthSRV && !depthDSV) {
				lastSkipReason_ = "noDepth";
				return false;
			}
			float ambient = 1.0f;
			if (auto* cal = RE::Calendar::GetSingleton(); cal && cal->gameHour) {
				const float hr = cal->gameHour->value;
				// Smooth daylight curve: full bright 9:30-16:30, twilight ramps, dark 20:00-05:30
				auto smoothstep = [](float e0, float e1, float x) {
					const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
					return t * t * (3.0f - 2.0f * t);
				};
				const float dawn = smoothstep(6.0f, 9.5f, hr);
				const float dusk = 1.0f - smoothstep(15.5f, 18.0f, hr);
				const float linearAmb = std::min(dawn, dusk);
				// Steeper sunset curve so distant grass settles naturally into blue-hour shadow.
				ambient = 0.03f + 0.97f * std::pow(linearAmb, 1.6f);
			}
			cb.depthInfo[0] = depthW_;
			cb.depthInfo[1] = depthH_;
			cb.depthInfo[2] = static_cast<float>(cfg_->distantDebugBands);
			cb.depthInfo[3] = ambient;

			cb.reactParams[0] = cfg_->reactiveBend ? cfg_->bendStrength : 0.0f;
			cb.reactParams[1] = cfg_->reactiveBend ? cfg_->bendFlatten : 0.0f;
			cb.reactParams[2] = std::max(0.0f, cfg_->windStrength);
			cb.reactParams[3] = std::clamp(cfg_->hdrBrightness, 0.2f, 2.5f);

			// Auto-detect FO4 Community Shaders (b5 SharedData) vs ENB vs Vanilla once.
			if (!backendDetected_) {
				backendDetected_ = true;
				hasCSModule_ = (GetModuleHandleW(L"FO4CommunityShaders.dll") != nullptr);
				std::error_code ec;
				hasENB_ = std::filesystem::exists("enbseries.ini", ec) || std::filesystem::exists("d3d11.dll", ec);
				REX::INFO("SGC [Renderer]: lighting backend detect -> CommunityShaders={}, ENB={}, VanillaFallback={}"sv,
					hasCSModule_, hasENB_, (!hasCSModule_ && !hasENB_));
			}
			// Check whether FO4CS SharedData constant buffer (slot b5, >= 688 bytes) is currently bound.
			ComPtr<ID3D11Buffer> csCB;
			if (hasCSModule_) {
				ctx->PSGetConstantBuffers(5, 1, &csCB);
				if (!csCB) {
					ctx->VSGetConstantBuffers(5, 1, &csCB);
				}
				if (csCB) {
					D3D11_BUFFER_DESC cbd{};
					csCB->GetDesc(&cbd);
					if (cbd.ByteWidth >= 688) {
						if (!loggedCSBind_) {
							loggedCSBind_ = true;
							REX::INFO("SGC [Renderer]: bound live FO4CS SharedData (b5, {} bytes) for weather/time lighting"sv, cbd.ByteWidth);
						}
						cb.backendInfo[0] = 1.0f;
						// Ensure PS sees b5 even if it was only bound on VS.
						ID3D11Buffer* psB5[1]{ csCB.Get() };
						ctx->PSSetConstantBuffers(5, 1, psB5);
					} else {
						csCB.Reset();
					}
				}
			}
			cb.backendInfo[1] = hasENB_ ? 1.0f : 0.0f;
			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				cb.backendInfo[2] = player->IsPipboyLightOn() ? 1.0f : 0.0f;
			}
			cb.lodParams[0] = std::clamp(cfg_->midFarBrightness, 0.2f, 2.5f);
			cb.lodParams[1] = std::clamp(cfg_->fogBlend, 0.0f, 1.0f);
			cb.lodParams[2] = std::clamp(cfg_->pipboyLight, 0.0f, 2.0f);
			cb.lodParams[3] = 0.0f;

			// Populate player + up to 5 closest nearby actors for reactive GPU grass bending (zero CPU per-grass cost).
			if (cfg_->reactiveBend) {
				if (auto* player = RE::PlayerCharacter::GetSingleton()) {
					const auto ppos = player->GetPosition();
					const float pRad = std::max(0.0f, cfg_->bendRadius);
					cb.actors[0][0] = ppos.x;
					cb.actors[0][1] = ppos.y;
					cb.actors[0][2] = ppos.z;
					cb.actors[0][3] = pRad;

					if (auto* pl = RE::ProcessLists::GetSingleton()) {
						struct NearActor { float distSq; float x, y, z; };
						NearActor nearActors[5]{};
						int count = 0;
						for (const auto& handle : pl->highActorHandles) {
							auto actor = handle.get();
							if (!actor || actor.get() == player) {
								continue;
							}
							const auto apos = actor->GetPosition();
							const float dx = apos.x - ppos.x;
							const float dy = apos.y - ppos.y;
							const float dz = apos.z - ppos.z;
							const float dSq = dx * dx + dy * dy + dz * dz;
							if (dSq > 1200.0f * 1200.0f) {
								continue;
							}
							if (count < 5) {
								nearActors[count++] = { dSq, apos.x, apos.y, apos.z };
							} else {
								int worst = 0;
								for (int k = 1; k < 5; ++k) {
									if (nearActors[k].distSq > nearActors[worst].distSq) worst = k;
								}
								if (dSq < nearActors[worst].distSq) {
									nearActors[worst] = { dSq, apos.x, apos.y, apos.z };
								}
							}
						}
						for (int k = 0; k < count; ++k) {
							cb.actors[k + 1][0] = nearActors[k].x;
							cb.actors[k + 1][1] = nearActors[k].y;
							cb.actors[k + 1][2] = nearActors[k].z;
							cb.actors[k + 1][3] = pRad * 0.8f;
						}
					}
				}
			}

			if (SUCCEEDED(ctx->Map(frameCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
				std::memcpy(mapped.pData, &cb, sizeof(cb));
				ctx->Unmap(frameCB_.Get(), 0);
			} else {
				lastSkipReason_ = "cbMapFail";
				return false;
			}

			ctx->OMSetRenderTargets(1, &backRTV, depthDSV);
			// Preserve the engine's exact active viewport on hardware-depth passes!
			// Fallout 4 uses MinDepth=0.01 (reserving 0..0.01 for 1st-person arms) and FSR/DRS
			// can render into a top-left sub-rect (e.g. 1706x960 inside a 2560x1440 DST[3]).
			// Pass #44 sometimes inherits a stale full-res viewport (2560x1440) from the prior pass,
			// so track the true active sub-rect of DST[3] and never blow grass past it.
			D3D11_VIEWPORT vp{};
			if (a_hardwareDepth && guard.numViewports > 0 && guard.viewports[0].Width > 0.0f && guard.viewports[0].Height > 0.0f) {
				vp = guard.viewports[0];
			} else {
				vp.Width = targetW;
				vp.Height = targetH;
				vp.MinDepth = 0.0f;
				vp.MaxDepth = 1.0f;
			}
			if (a_hardwareDepth && dIdx >= 0 && dIdx < 13) {
				// ALWAYS enforce Fallout 4's world depth range (0.01..1.00) on hardware-depth passes!
				// Post-process passes inherit 0.00..1.00 and 1st-person weapon passes use 0.00..0.01 — neither matches DST[3].
				vp.MinDepth = 0.01f;
				vp.MaxDepth = 1.00f;
				// Record any genuine world-depth sub-rect viewport we observe from the engine.
				if (vp.Width > 0.0f && vp.Height > 0.0f && (vp.Width < targetW - 2.0f || vp.Height < targetH - 2.0f)) {
					if (!hasSubVp_ || static_cast<int>(vp.Width) != static_cast<int>(subVp_.Width) || static_cast<int>(vp.Height) != static_cast<int>(subVp_.Height)) {
						subVp_ = vp;
						hasSubVp_ = true;
						REX::INFO("SGC [Renderer]: locked DRS/FSR active viewport ({:.0f},{:.0f} {:.0f}x{:.0f}, z={:.2f}..{:.2f}) inside ({:.0f}x{:.0f})"sv,
							vp.TopLeftX, vp.TopLeftY, vp.Width, vp.Height, vp.MinDepth, vp.MaxDepth, targetW, targetH);
					}
				} else if (!dstBoundsProbed_) {
					// First frame saw full-res viewport: check cached sub-rect for this target resolution first
					// (skips the ~1.2s synchronous GPU CopyResource + Map stall on every subsequent launch!).
					dstBoundsProbed_ = true;
					const auto cachePath = std::filesystem::path("Data/F4SE/Plugins/SeasonGrassCache.vp");
					{
						std::ifstream vin(cachePath);
						int cw = 0, ch = 0, tw = 0, th = 0;
						if (vin >> cw >> ch >> tw >> th && tw == static_cast<int>(targetW) && th == static_cast<int>(targetH) &&
							cw > 320 && ch > 180 && (cw < tw - 16 || ch < th - 16)) {
							subVp_ = vp;
							subVp_.TopLeftX = 0.0f;
							subVp_.TopLeftY = 0.0f;
							subVp_.Width = static_cast<float>(cw);
							subVp_.Height = static_cast<float>(ch);
							hasSubVp_ = true;
							REX::INFO("SGC [Renderer]: loaded cached DST[{}] active sub-rect ({}x{} inside {}x{}, z={:.2f}..{:.2f})"sv,
								dIdx, cw, ch, tw, th, subVp_.MinDepth, subVp_.MaxDepth);
						}
					}
					const auto& pdt = rd->depthStencilTargets[dIdx];
					if (!hasSubVp_ && pdt.texture) {
						D3D11_TEXTURE2D_DESC td{};
						pdt.texture->GetDesc(&td);
						if (td.Format == DXGI_FORMAT_R24G8_TYPELESS && td.Width >= 640 && td.Height >= 360) {
							D3D11_TEXTURE2D_DESC sd{};
							sd.Width = td.Width; sd.Height = td.Height; sd.MipLevels = 1; sd.ArraySize = 1;
							sd.Format = td.Format; sd.SampleDesc.Count = 1;
							sd.Usage = D3D11_USAGE_STAGING; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
							ComPtr<ID3D11Texture2D> staging;
							if (SUCCEEDED(rd->device->CreateTexture2D(&sd, nullptr, &staging))) {
								ctx->CopyResource(staging.Get(), pdt.texture);
								D3D11_MAPPED_SUBRESOURCE ms{};
								if (SUCCEEDED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &ms))) {
									auto sampleAt = [&](UINT x, UINT y) {
										const auto* row = static_cast<const std::uint8_t*>(ms.pData) + static_cast<std::size_t>(y) * ms.RowPitch;
										std::uint32_t raw = 0;
										std::memcpy(&raw, row + static_cast<std::size_t>(x) * 4u, 4);
										return static_cast<float>(raw & 0x00FFFFFFu) / static_cast<float>(0x00FFFFFFu);
									};
									// Find bottommost non-cleared pixel across a few interior columns (ground is never z=1.0).
									UINT maxY = 0;
									for (UINT cx : { td.Width / 4, td.Width / 2, (td.Width * 5) / 8 }) {
										for (UINT y = td.Height; y-- > 0; ) {
											if (sampleAt(cx, y) < 0.99999f) {
												maxY = std::max(maxY, y + 1);
												break;
											}
										}
									}
									// Find rightmost non-cleared pixel across a couple lower-mid rows.
									UINT maxX = 0;
									for (UINT ry : { td.Height / 2, (td.Height * 5) / 8 }) {
										for (UINT x = td.Width; x-- > 0; ) {
											if (sampleAt(x, ry) < 0.99999f) {
												maxX = std::max(maxX, x + 1);
												break;
											}
										}
									}
									ctx->Unmap(staging.Get(), 0);
									if (maxX > 320 && maxY > 180 && (maxX < td.Width - 16 || maxY < td.Height - 16)) {
										subVp_ = vp;
										subVp_.TopLeftX = 0.0f;
										subVp_.TopLeftY = 0.0f;
										subVp_.Width = static_cast<float>(maxX);
										subVp_.Height = static_cast<float>(maxY);
										hasSubVp_ = true;
										std::ofstream vout(cachePath, std::ios::trunc);
										if (vout) {
											vout << maxX << ' ' << maxY << ' ' << td.Width << ' ' << td.Height << '\n';
										}
										REX::INFO("SGC [Renderer]: probed & cached DST[{}] active sub-rect ({}x{} inside {}x{}, z={:.2f}..{:.2f})"sv,
											dIdx, maxX, maxY, td.Width, td.Height, subVp_.MinDepth, subVp_.MaxDepth);
									}
								}
							}
						}
					}
				}
				// If pass #44 handed us a stale full-res viewport while DST[3] is sub-rect, override to subVp_!
				if (hasSubVp_ && (vp.Width >= targetW - 2.0f && vp.Height >= targetH - 2.0f)) {
					vp.TopLeftX = subVp_.TopLeftX;
					vp.TopLeftY = subVp_.TopLeftY;
					vp.Width = subVp_.Width;
					vp.Height = subVp_.Height;
				}
			}
			ctx->RSSetViewports(1, &vp);
			ctx->RSSetState(rasterState_.Get());
			ctx->OMSetDepthStencilState(depthState_.Get(), 0);
			const float bf[4]{};
			ctx->OMSetBlendState(blendState_.Get(), bf, 0xFFFFFFFF);
			ctx->IASetInputLayout(inputLayout_.Get());
			ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			ctx->VSSetShader(vs_.Get(), nullptr, 0);
			ctx->PSSetShader(ps_.Get(), nullptr, 0);
			ID3D11Buffer* cbs[1]{ frameCB_.Get() };
			ctx->VSSetConstantBuffers(0, 1, cbs);
			ctx->PSSetConstantBuffers(0, 1, cbs);
			ID3D11SamplerState* samps[2]{ depthSampler_.Get(), colorSampler_.Get() };
			ctx->PSSetSamplers(0, 2, samps);

			std::size_t realMeshBatches = 0;
			for (const auto& br : cachedRanges_) {
				const bool useReal = (br.mesh && br.mesh->valid);
				const bool useTex = (useReal && br.mesh->diffuseSRV != nullptr);
				const bool useNorm = (useTex && br.mesh->normalSRV != nullptr);
				if (useReal) {
					++realMeshBatches;
				}

				cb.screenInfo[3] = useTex ? 1.0f : 0.0f;
				cb.backendInfo[3] = useReal ? br.mesh->alphaTestRef : 0.22f;
				cb.lodParams[3] = useNorm ? ((br.mesh->hasVertexTangents) ? 2.0f : 1.0f) : 0.0f;
				if (SUCCEEDED(ctx->Map(frameCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
					std::memcpy(mapped.pData, &cb, sizeof(cb));
					ctx->Unmap(frameCB_.Get(), 0);
				}

				ID3D11ShaderResourceView* srvs[3]{
					depthSRV,
					useTex ? br.mesh->diffuseSRV.Get() : nullptr,
					useNorm ? br.mesh->normalSRV.Get() : nullptr
				};
				ctx->PSSetShaderResources(0, 3, srvs);

				ID3D11Buffer* vbs[2]{ useReal ? br.mesh->vb.Get() : tuftVB_.Get(), instanceVB_.Get() };
				UINT strides[2]{ sizeof(TuftVertex), sizeof(GpuInstance) };
				UINT offsets[2]{ 0, 0 };
				ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
				ctx->IASetIndexBuffer(useReal ? br.mesh->ib.Get() : tuftIB_.Get(), DXGI_FORMAT_R16_UINT, 0);

				ctx->DrawIndexedInstanced(
					useReal ? br.mesh->indexCount : tuftIndexCount_,
					static_cast<UINT>(br.count),
					0, 0, static_cast<UINT>(br.start));
			}

			const auto now = std::chrono::steady_clock::now();
			if (now - lastLog_ >= std::chrono::seconds(10)) {
				lastLog_ = now;
				// Project first instance through cb.viewProj to verify NDC/clip polarity
				const auto& s0 = gpuInstances_[0];
				const float px = s0.row0[3], py = s0.row1[3], pz = s0.row2[3];
				const float cx = cb.viewProj[0] * px + cb.viewProj[1] * py + cb.viewProj[2] * pz + cb.viewProj[3];
				const float cy = cb.viewProj[4] * px + cb.viewProj[5] * py + cb.viewProj[6] * pz + cb.viewProj[7];
				const float cz = cb.viewProj[8] * px + cb.viewProj[9] * py + cb.viewProj[10] * pz + cb.viewProj[11];
				const float cw = cb.viewProj[12] * px + cb.viewProj[13] * py + cb.viewProj[14] * pz + cb.viewProj[15];
				const float invW = (std::abs(cw) > 1e-5f) ? (1.0f / cw) : 0.0f;
				REX::INFO("SGC [Renderer]: Stage1B drew {} inst ({}/{} realNIF, depthSRV={}, wsCulled={}) vp=({:.0f}x{:.0f},z={:.2f}..{:.2f}) at ({:.0f},{:.0f},{:.0f}) | rt10Exit=(bind {}->{}, rt={}, dsv={}, prevMax={}, draws={}, skip={}) | sample0 clipW={:.1f} ndc=({:.2f},{:.2f},{:.4f})"sv,
					gpuInstances_.size(), realMeshBatches, cachedRanges_.size(), depthSRV != nullptr,
					DistantGrass::RingManager::GetSingleton().GetLastWorkshopCulled(),
					vp.Width, vp.Height, vp.MinDepth, vp.MaxDepth,
					eye.x, eye.y, eye.z,
					lastExitBindSeq_, rt10BindSeq_, lastExitRT_, lastExitDsv_, lastFrameRt10Binds_, fallbackDraws_, missedFrames_,
					cw, cx * invW, cy * invW, cz * invW);
			}
			return true;
		}

		Config* cfg_ = nullptr;
		Present_t realPresent_ = nullptr;
		OMSetRT_t realOMSetRT_ = nullptr;
		std::atomic<bool> hookInstalled_{ false };
		bool inDraw_ = false;
		bool drewThisFrame_ = false;
		bool sawRt10RW_ = false;
		bool sawRt10RO_ = false;
		int rt10BindSeq_ = 0;
		bool resourcesReady_ = false;
		bool depthProbed_ = false;
		bool backendDetected_ = false;
		bool hasCSModule_ = false;
		bool hasENB_ = false;
		bool loggedCSBind_ = false;
		bool depthSameRes_ = false;
		int resolvedDepthIdx_ = -1;
		bool dstBoundsProbed_ = false;
		bool hasSubVp_ = false;
		D3D11_VIEWPORT subVp_{};
		float depthW_ = 1920.0f;
		float depthH_ = 1080.0f;
		std::uint32_t frameCounter_ = 0;
		UINT tuftIndexCount_ = 0;
		std::size_t instanceCap_ = 0;
		std::chrono::steady_clock::time_point startTime_{};
		std::chrono::steady_clock::time_point lastLog_{};

		ComPtr<ID3D11VertexShader> vs_;
		ComPtr<ID3D11PixelShader> ps_;
		ComPtr<ID3D11InputLayout> inputLayout_;
		ComPtr<ID3D11Buffer> tuftVB_;
		ComPtr<ID3D11Buffer> tuftIB_;
		ComPtr<ID3D11Buffer> instanceVB_;
		ComPtr<ID3D11Buffer> frameCB_;
		ComPtr<ID3D11RasterizerState> rasterState_;
		ComPtr<ID3D11DepthStencilState> depthState_;
		ComPtr<ID3D11BlendState> blendState_;
		ComPtr<ID3D11SamplerState> depthSampler_;
		ComPtr<ID3D11SamplerState> colorSampler_;
		GrassMeshCache::Cache meshCache_;

		std::vector<DistantGrass::DrawBatch> batches_;
		std::vector<GpuInstance> gpuInstances_;
		struct BatchRange { std::size_t start; std::size_t count; const GrassMeshCache::GpuGrassMesh* mesh; };
		std::vector<BatchRange> cachedRanges_;
		RE::NiPoint3 lastSnapEye_{};
		std::uint64_t lastSnapVer_ = 0;
		float lastSnapFadeStart_ = -1.0f;
		float lastSnapMaxDist_ = -1.0f;
		float lastSnapNearStart_ = -1.0f;
		float lastSnapNearEnd_ = -1.0f;
		std::size_t lastSnapMaxInst_ = 0;
		float lastSnapDensity_ = -1.0f;
		bool instanceVBDirty_ = true;
		std::uint32_t missedFrames_ = 0;
		std::uint32_t fallbackDraws_ = 0;
		int vatsCooldownFrames_ = 0;
		bool traceActive_ = false;
		bool traceDone_ = false;
		int traceCount_ = 0;
		int lastExitBindSeq_ = 0;
		int lastExitRT_ = -1;
		const char* lastExitDsv_ = "none";
		int lastFrameRt10Binds_ = 0;
		int lastMissBinds_ = 0;
		bool lastMissSawRW_ = false;
		ID3D11RenderTargetView* lastRt10RTV_ = nullptr;
		ID3D11DepthStencilView* lastRt10DSV_ = nullptr;
		const char* lastSkipReason_ = "noMatch";
		std::chrono::steady_clock::time_point lastMissLog_{};
	};
}
