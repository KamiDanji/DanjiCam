// Danji Cam — Cyberpunk Anime Chromatic Glitch GPU effect (HLSL SM 5.0, Direct3D 11).
// Samples sceneBelow (t0) with RGB channel split and animated horizontal glitch slices.

Texture2D<float4> gSceneBelow  : register(t0);
SamplerState      gLinearClamp : register(s0);

cbuffer GlitchParams : register(b0) {
    float2 targetSize;
    float  elapsedTime;
    float  intensity;
    float  rgbSplit;
    float  glitchSpeed;
    uint   hasSource;
    float  burstBoost;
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

float hash11(float p) {
    p = frac(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return frac(p);
}

float4 PSMain(VSOut input) : SV_Target {
    float2 uv = input.uv;
    float strength = saturate(intensity + burstBoost);
    if (strength <= 0.001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float tBucket = floor(elapsedTime * max(glitchSpeed * 12.0, 1.0));
    float band    = floor(uv.y * 28.0);
    float bandRnd = hash11(band + tBucket * 19.7);
    float slice   = step(0.74 - 0.25 * strength, bandRnd);
    float shift   = (hash11(band * 3.1 + tBucket) - 0.5) * 0.06 * strength * slice;

    float split = rgbSplit * (0.008 + 0.014 * strength);
    float2 uvBase = float2(saturate(uv.x + shift), uv.y);

    float3 rgb = float3(0.0, 0.0, 0.0);
    float  a   = 0.0;

    if (hasSource != 0u) {
        float r = gSceneBelow.Sample(gLinearClamp, float2(saturate(uvBase.x + split), uvBase.y)).r;
        float g = gSceneBelow.Sample(gLinearClamp, uvBase).g;
        float b = gSceneBelow.Sample(gLinearClamp, float2(saturate(uvBase.x - split), uvBase.y)).b;
        rgb = float3(r, g, b);
        a   = saturate(0.45 * strength + 0.55 * slice * strength);
    } else {
        // Stylized neon scanline fallback when no sceneBelow is bound.
        float scan = 0.5 + 0.5 * sin(uv.y * targetSize.y * 1.5);
        rgb = float3(0.95, 0.18, 0.65) * slice + float3(0.15, 0.85, 1.0) * (1.0 - slice) * scan;
        a   = saturate((0.35 + 0.55 * slice) * strength);
    }

    return float4(rgb * a, a);
}
