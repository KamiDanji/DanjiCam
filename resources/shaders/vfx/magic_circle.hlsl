// Danji Cam — Hand-Anchored Anime Magic Circle GPU effect (HLSL SM 5.0, Direct3D 11).
// Rotating arcane rings, hexagram star, and glowing rune ticks anchored to hand or face.

cbuffer MagicCircleParams : register(b0) {
    float4 runeColor;
    float2 anchorPos;
    float2 targetSize;
    float  elapsedTime;
    float  radius;
    float  spinSpeed;
    float  glowIntensity;
    float  burstBoost;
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

float sdSegment(float2 p, float2 a, float2 b) {
    float2 pa = p - a;
    float2 ba = b - a;
    float h = saturate(dot(pa, ba) / max(dot(ba, ba), 1e-5));
    return length(pa - ba * h);
}

float sdEquilateralTri(float2 p, float r) {
    const float k = 1.7320508;
    p.x = abs(p.x) - r;
    p.y = p.y + r / k;
    if (p.x + k * p.y > 0.0) {
        p = float2(p.x - k * p.y, -k * p.x - p.y) * 0.5;
    }
    p.x -= clamp(p.x, -2.0 * r, 0.0);
    return -length(p) * sign(p.y);
}

float4 PSMain(VSOut input) : SV_Target {
    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 rel = input.uv - anchorPos;
    rel.x *= aspect;

    float r = max(radius, 0.04);
    float2 p = rel / r;
    float d = length(p);

    float angle = elapsedTime * spinSpeed + burstBoost * 0.8;
    float cs = cos(angle);
    float sn = sin(angle);
    float2 pr = float2(p.x * cs - p.y * sn, p.x * sn + p.y * cs);

    // Outer double ring + inner ring
    float ringOuter = exp(-abs(d - 0.96) * 42.0);
    float ringMid   = exp(-abs(d - 0.78) * 52.0);
    float ringInner = exp(-abs(d - 0.42) * 46.0);

    // Counter-rotating hexagram (two overlaid triangles)
    float t1 = abs(sdEquilateralTri(pr, 0.62));
    float t2 = abs(sdEquilateralTri(float2(pr.x, -pr.y), 0.62));
    float star = exp(-min(t1, t2) * 38.0);

    // Radial rune ticks between outer and mid rings
    float theta = atan2(pr.y, pr.x);
    float sector = abs(frac((theta / 6.2831853) * 16.0) - 0.5);
    float tickBand = smoothstep(0.79, 0.82, d) * (1.0 - smoothstep(0.92, 0.95, d));
    float ticks = (1.0 - smoothstep(0.08, 0.18, sector)) * tickBand;

    // Soft center energy halo
    float coreHalo = exp(-d * d * 4.5) * 0.35;

    float pattern = saturate(ringOuter + ringMid * 0.9 + ringInner * 0.8 + star * 0.85 + ticks * 0.85 + coreHalo);
    float energy = pattern * glowIntensity * (1.0 + burstBoost * 0.85);
    float alpha = saturate(pattern * (0.95 + burstBoost * 0.25));

    float3 rgb = runeColor.rgb * energy + float3(1.0, 1.0, 1.0) * (pattern * pattern * 0.35 * glowIntensity);
    return float4(rgb * alpha, alpha);
}
