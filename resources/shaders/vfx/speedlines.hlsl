// Danji Cam — Anime Speedlines GPU effect (HLSL SM 5.0, Direct3D 11).
// Radial manga action lines focusing on the tracked face or anchor point.

cbuffer SpeedlinesParams : register(b0) {
    float2 anchorPos;
    float2 targetSize;
    float  elapsedTime;
    float  lineDensity;
    float  innerRadius;
    uint   inverted;      // 0 = bright anime lines, 1 = dark manga ink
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
    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 d = input.uv - anchorPos;
    d.x *= aspect;

    float radius = length(d);
    float angle  = atan2(d.y, d.x);

    float spokes = 42.0 + lineDensity * 110.0;
    float sector = floor((angle + 3.14159265) / 6.2831853 * spokes);
    float jitter = hash11(sector + floor(elapsedTime * 18.0) * 13.7);
    float radialMask = smoothstep(innerRadius + jitter * 0.22, innerRadius + 0.42 + jitter * 0.15, radius);

    float sectorFrac = frac((angle + 3.14159265) / 6.2831853 * spokes);
    float spike = 1.0 - smoothstep(0.0, 0.14 + 0.18 * lineDensity, abs(sectorFrac - 0.5));
    float alpha = saturate(radialMask * spike * step(0.35, jitter) * 0.85);

    float3 rgb = (inverted != 0u) ? float3(0.04, 0.04, 0.07) : float3(0.98, 0.98, 1.0);
    return float4(rgb * alpha, alpha);
}
