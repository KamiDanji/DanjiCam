// Danji Cam — Cinematic Soft Bloom GPU effect (HLSL SM 5.0, Direct3D 11).
// Samples sceneBelow (t0) with a bright-pass threshold and 9-tap dreamy anime
// glow kernel in linear RGBA16F.

Texture2D<float4> gSceneBelow  : register(t0);
SamplerState      gLinearClamp : register(s0);

cbuffer BloomParams : register(b0) {
    float2 targetSize;
    float  threshold;
    float  strength;
    uint   hasSource;
    float3 pad0;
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

float3 extractBright(float3 rgb, float thresh) {
    float luma = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    float soft = smoothstep(thresh * 0.8, thresh * 1.25 + 0.05, luma);
    return rgb * soft;
}

float4 PSMain(VSOut input) : SV_Target {
    if (hasSource == 0u || strength <= 0.001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float2 texel = (1.0 / max(targetSize, float2(1.0, 1.0))) * 4.5;
    static const float2 kOffsets[9] = {
        float2( 0.0,  0.0),
        float2( 1.0,  0.0), float2(-1.0,  0.0),
        float2( 0.0,  1.0), float2( 0.0, -1.0),
        float2( 1.5,  1.5), float2(-1.5,  1.5),
        float2( 1.5, -1.5), float2(-1.5, -1.5)
    };
    static const float kWeights[9] = {
        0.24, 0.12, 0.12, 0.12, 0.12, 0.07, 0.07, 0.07, 0.07
    };

    float3 accum = float3(0.0, 0.0, 0.0);
    for (int i = 0; i < 9; ++i) {
        float3 s = gSceneBelow.Sample(gLinearClamp, input.uv + kOffsets[i] * texel).rgb;
        accum += extractBright(s, threshold) * kWeights[i];
    }

    // Subtle warm anime highlight tint.
    float3 bloomRgb = accum * float3(1.06, 0.99, 1.03) * strength;
    float alpha = saturate(max(bloomRgb.r, max(bloomRgb.g, bloomRgb.b)));
    return float4(bloomRgb, alpha);
}
