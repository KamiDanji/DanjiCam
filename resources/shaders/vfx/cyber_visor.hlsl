// Danji Cam — Face-Anchored Anime Cyber Visor GPU effect (HLSL SM 5.0, Direct3D 11).
// Glowing futuristic translucent shades spanning the tracked eyes with animated scanline sweep.

cbuffer CyberVisorParams : register(b0) {
    float4 visorColor;
    float2 anchorPos;
    float2 targetSize;
    float  elapsedTime;
    float  visorWidth;
    float  glowIntensity;
    float  headRollRad;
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

float sdRoundedBox(float2 p, float2 b, float r) {
    float2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float4 PSMain(VSOut input) : SV_Target {
    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 rel = input.uv - anchorPos;
    rel.x *= aspect;

    // Rotate into head-aligned space
    float cs = cos(-headRollRad);
    float sn = sin(-headRollRad);
    rel = float2(rel.x * cs - rel.y * sn, rel.x * sn + rel.y * cs);

    float w = max(visorWidth, 0.06);
    // Position across the eye bridge (slightly above nose tip)
    float2 local = (rel - float2(0.0, -w * 0.24)) / w;

    // Sleek cyber visor silhouette with subtle nose bridge notch
    float notch = exp(-local.x * local.x * 28.0) * max(0.0, local.y - 0.06) * 0.28;
    float sdf = sdRoundedBox(local - float2(0.0, -notch), float2(0.95, 0.28), 0.10);

    float fillMask = 1.0 - smoothstep(-0.015, 0.015, sdf);
    float rimMask  = exp(-abs(sdf) * 34.0);

    // Animated diagonal holographic sweep + fine scanlines
    float sweepPos = frac(elapsedTime * 0.45) * 3.0 - 1.5;
    float sweep = exp(-abs((local.x + local.y * 0.6) - sweepPos) * 8.0) * fillMask;
    float scanlines = 0.85 + 0.15 * sin(local.y * 75.0 + elapsedTime * 6.0);

    float3 fillRgb = visorColor.rgb * (0.42 * scanlines + sweep * 1.1) * glowIntensity;
    float3 rimRgb  = (visorColor.rgb * 1.35 + float3(0.4, 0.5, 0.6)) * rimMask * glowIntensity;

    float alpha = saturate(fillMask * 0.68 + rimMask * 0.92);
    float3 rgb  = (fillRgb * fillMask + rimRgb) * alpha;
    return float4(rgb, alpha);
}
