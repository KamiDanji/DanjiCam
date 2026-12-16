// Danji Cam — Anime Power Aura GPU effect (HLSL SM 5.0, Direct3D 11).
// Fullscreen pass sampling optional person segmentation matte (t0) to render
// animated HDR energy flames around the silhouette.

Texture2D<float> gSegmentation : register(t0);
SamplerState     gLinearClamp  : register(s0);

cbuffer AuraParams : register(b0) {
    float4 auraColor;
    float2 targetSize;
    float  elapsedTime;
    float  intensity;
    float  edgeWidth;
    uint   styleIndex;     // 0=Electric, 1=Ki Flame, 2=Sakura Mist, 3=Void
    uint   hasSegmentation;
    float  pad0;
};

struct VSOut {
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
};

VSOut VSMain(uint vertexId : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    o.uv       = uv;
    o.position = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float hash21(float2 p) {
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float valueNoise(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + float2(1.0, 0.0));
    float c = hash21(i + float2(0.0, 1.0));
    float d = hash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float fbm(float2 p) {
    float v = 0.0;
    float amp = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += amp * valueNoise(p);
        p *= 2.05;
        amp *= 0.5;
    }
    return v;
}

float4 PSMain(VSOut input) : SV_Target {
    float2 uv = input.uv;
    float rim = 0.0;

    if (hasSegmentation != 0u) {
        // M2.3b contract (docs/api/tracking.md): R8 matte, 256x256 stretched over the whole frame
        // (matte UV = frame UV, 1 = person, 0 = background). Resolution-independent 8-tap rim.
        float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
        float center = gSegmentation.Sample(gLinearClamp, uv);
        float2 off = float2(edgeWidth * 0.045 / aspect, edgeWidth * 0.045);
        float2 diag = off * 0.70710678;

        float maxNeighbor = center;
        maxNeighbor = max(maxNeighbor, gSegmentation.Sample(gLinearClamp, uv + float2( off.x,  0.0)));
        maxNeighbor = max(maxNeighbor, gSegmentation.Sample(gLinearClamp, uv + float2(-off.x,  0.0)));
        maxNeighbor = max(maxNeighbor, gSegmentation.Sample(gLinearClamp, uv + float2( 0.0,  off.y)));
        maxNeighbor = max(maxNeighbor, gSegmentation.Sample(gLinearClamp, uv + float2( 0.0, -off.y)));
        maxNeighbor = max(maxNeighbor, gSegmentation.Sample(gLinearClamp, uv + float2( diag.x,  diag.y)));
        maxNeighbor = max(maxNeighbor, gSegmentation.Sample(gLinearClamp, uv + float2(-diag.x,  diag.y)));
        maxNeighbor = max(maxNeighbor, gSegmentation.Sample(gLinearClamp, uv + float2( diag.x, -diag.y)));
        maxNeighbor = max(maxNeighbor, gSegmentation.Sample(gLinearClamp, uv + float2(-diag.x, -diag.y)));
        rim = saturate((maxNeighbor - center) * 1.85);
    } else {
        // Stylized studio silhouette fallback when tracking matte is absent.
        float2 c = (uv - float2(0.5, 0.58)) * float2(1.6, 1.0);
        float d = abs(length(c) - 0.38);
        rim = exp(-d / max(edgeWidth * 0.16, 0.01));
    }

    float speed = (styleIndex == 0u) ? 4.2 : (styleIndex == 2u ? 1.4 : 2.6);
    float freq  = (styleIndex == 0u) ? 9.0 : 5.5;
    float n     = fbm(uv * freq + float2(0.0, elapsedTime * speed));

    float energy = rim * (0.45 + 1.15 * n) * intensity;
    float3 baseCol = auraColor.rgb;
    if (styleIndex == 3u) {
        baseCol = lerp(float3(0.35, 0.08, 0.75), auraColor.rgb, n);
    }

    float3 hdr = baseCol * energy + float3(0.95, 0.98, 1.0) * pow(saturate(energy), 2.5) * 0.6;
    float alpha = saturate(energy * 0.75);
    return float4(hdr, alpha);
}
