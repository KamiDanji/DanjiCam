// Danji Cam — Face-Anchored Anime Halo GPU effect (HLSL SM 5.0, Direct3D 11).
// Glowing celestial/cyber ring floating above the tracked head, tilted with head roll.

cbuffer HaloParams : register(b0) {
    float4 haloColor;
    float2 anchorPos;
    float2 targetSize;
    float  elapsedTime;
    float  radius;
    float  heightOffset;
    float  glowIntensity;
    float  headRollRad;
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

float4 PSMain(VSOut input) : SV_Target {
    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 rel = input.uv - anchorPos;
    rel.x *= aspect;

    // Rotate into head-aligned space
    float cs = cos(-headRollRad);
    float sn = sin(-headRollRad);
    rel = float2(rel.x * cs - rel.y * sn, rel.x * sn + rel.y * cs);

    float bob = sin(elapsedTime * 2.6) * 0.008;
    float r = max(radius, 0.04);
    float2 local = rel - float2(0.0, -heightOffset + bob);

    // Perspective-foreshortened ellipse (flat glowing ring above head)
    float2 e = float2(local.x / r, local.y / (r * 0.28));
    float d = abs(length(e) - 1.0);

    float coreRing  = exp(-d * 18.0);
    float outerGlow = exp(-d * 5.2) * 0.55;
    float shimmer   = 0.88 + 0.12 * sin(atan2(e.y, e.x) * 4.0 + elapsedTime * 3.5);

    float energy = (coreRing + outerGlow) * shimmer * glowIntensity;
    float alpha  = saturate((coreRing * 0.95 + outerGlow * 0.7) * min(glowIntensity, 1.4));
    float3 rgb   = haloColor.rgb * energy + float3(1.0, 0.98, 0.92) * (coreRing * coreRing * 0.65 * glowIntensity);
    return float4(rgb * alpha, alpha);
}
