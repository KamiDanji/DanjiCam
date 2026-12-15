// Danji Cam — Cinematic Anime Rain GPU effect (HLSL SM 5.0, Direct3D 11).
// Multi-layer parallax diagonal rain streaks with soft moonlight shimmer.

cbuffer RainParams : register(b0) {
    float4 rainColor;
    float2 targetSize;
    float  elapsedTime;
    float  density;
    float  windAngle;
    float  fallSpeed;
    float2 pad0;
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
    p = frac(p * float2(234.34, 435.345));
    p += dot(p, p + 34.23);
    return frac(p.x * p.y);
}

float rainLayer(float2 uv, float cols, float speed, float t, float dens) {
    float2 st = float2(uv.x * cols, uv.y * (cols * 0.12) - t * speed);
    float2 id = floor(st);
    float2 f  = frac(st);

    float rnd = hash21(id);
    float res = 0.0;
    if (rnd <= dens) {
        float xOff = 0.2 + 0.6 * hash21(id + float2(17.3, 9.1));
        float width = 1.0 - smoothstep(0.0, 0.075, abs(f.x - xOff));
        float taper = smoothstep(0.0, 0.85, f.y) * (1.0 - smoothstep(0.88, 1.0, f.y));
        res = width * taper * (0.55 + 0.45 * rnd);
    }
    return res;
}

float4 PSMain(VSOut input) : SV_Target {
    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 uv = input.uv;
    uv.x = (uv.x - 0.5) * aspect + 0.5;
    // Skew horizontally by wind angle for cinematic anime diagonal rain.
    uv.x += (uv.y - 0.5) * windAngle;

    float d = saturate(density);
    float l1 = rainLayer(uv, 36.0, 2.2 * fallSpeed, elapsedTime, d * 0.55);
    float l2 = rainLayer(uv + float2(0.37, 0.19), 64.0, 1.6 * fallSpeed, elapsedTime, d * 0.45) * 0.65;
    float l3 = rainLayer(uv + float2(0.71, 0.53), 96.0, 1.1 * fallSpeed, elapsedTime, d * 0.35) * 0.40;

    float energy = saturate(l1 + l2 + l3);
    float3 rgb = rainColor.rgb * energy * 1.25;
    return float4(rgb, energy * 0.85);
}
