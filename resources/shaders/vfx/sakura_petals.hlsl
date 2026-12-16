// Danji Cam — Sakura Petals GPU effect (HLSL SM 5.0, Direct3D 11).
// Simulates drifting cherry blossom petals with wind turbulence, 3D flutter
// foreshortening, and notched SDF petal rendering into premultiplied RGBA16F.

struct SakuraPetal {
    float2 pos;
    float2 vel;
    float  age;
    float  lifetime;
    float  size;
    float  rotation;
    float  tumblePhase;
    float  tumbleSpeed;
    float  depth;        // [0.4, 1.2] parallax scale
    float  pad;
};

cbuffer SakuraParams : register(b0) {
    float4 tintColor;
    float2 targetSize;
    float  deltaTime;
    float  elapsedTime;
    float  emissionRate;
    float  windStrength;
    uint   maxParticles;
    uint   frameIndex;
    uint   burstCount;
    uint   resetFlag;
    float2 pad0;
};

uint hashU32(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float rand01(uint seed) {
    return float(hashU32(seed)) * (1.0 / 4294967296.0);
}

RWStructuredBuffer<SakuraPetal> gPetalsRW : register(u0);

[numthreads(64, 1, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID) {
    uint idx = dispatchThreadId.x;
    if (idx >= maxParticles) return;

    SakuraPetal p = gPetalsRW[idx];
    if (resetFlag != 0u) {
        p.lifetime = 0.0;
        p.age = 0.0;
        if (burstCount == 0u) {
            gPetalsRW[idx] = p;
            return;
        }
    }

    if (p.lifetime > 0.0) {
        p.age += deltaTime;
        if (p.age >= p.lifetime || p.pos.y > 1.15 || p.pos.x < -0.2 || p.pos.x > 1.2) {
            p.lifetime = 0.0;
        } else {
            float gust = sin(elapsedTime * 1.9 + p.tumblePhase) * 0.08;
            p.pos.x += (p.vel.x + windStrength * 0.25 * p.depth + gust) * deltaTime;
            p.pos.y += (p.vel.y * p.depth) * deltaTime;
            p.rotation += (0.8 + 0.6 * sin(elapsedTime * 2.3 + p.tumblePhase)) * deltaTime;
            p.tumblePhase += p.tumbleSpeed * deltaTime;
        }
    }

    if (p.lifetime <= 0.0) {
        uint seed = idx * 2053u + frameIndex * 8191u + 29u;
        bool spawn = false;
        bool isBurst = false;
        if (burstCount > 0u && idx < burstCount) {
            spawn = true;
            isBurst = true;
        } else if (emissionRate > 0.0 && maxParticles > 0u) {
            float prob = saturate((emissionRate * deltaTime) / float(maxParticles));
            if (rand01(seed) < prob) spawn = true;
        }
        if (spawn) {
            float r0 = rand01(seed + 1u);
            float r1 = rand01(seed + 2u);
            float r2 = rand01(seed + 3u);
            float r3 = rand01(seed + 4u);
            float r4 = rand01(seed + 5u);
            p.pos.x       = r0 * 1.1 - 0.05;
            p.pos.y       = isBurst ? (0.05 + r1 * 0.65) : (-0.06 - r1 * 0.12);
            p.vel.x       = (r2 - 0.5) * 0.08;
            p.vel.y       = 0.14 + r3 * 0.12;
            p.age         = 0.0;
            p.lifetime    = 4.5 + r4 * 3.5;
            p.depth       = 0.45 + r2 * 0.75;
            p.size        = 0.022 * p.depth;
            p.rotation    = r0 * 6.2831853;
            p.tumblePhase = r1 * 6.2831853;
            p.tumbleSpeed = 2.0 + r3 * 2.5;
            p.pad         = 0.0;
        }
    }

    gPetalsRW[idx] = p;
}

StructuredBuffer<SakuraPetal> gPetals : register(t0);

struct VSOut {
    float4 position : SV_Position;
    float2 localUv  : TEXCOORD0;
    float  alpha    : TEXCOORD1;
    float  flutter  : TEXCOORD2;
};

static const float2 kQuadCorners[6] = {
    float2(-1.0, -1.0), float2( 1.0, -1.0), float2(-1.0,  1.0),
    float2(-1.0,  1.0), float2( 1.0, -1.0), float2( 1.0,  1.0)
};

VSOut VSMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID) {
    VSOut o;
    SakuraPetal p = gPetals[instanceId];
    if (p.lifetime <= 0.0 || p.age >= p.lifetime) {
        o.position = float4(2.0, 2.0, 0.0, 1.0);
        o.localUv  = float2(0.0, 0.0);
        o.alpha    = 0.0;
        o.flutter  = 1.0;
        return o;
    }

    float t = saturate(p.age / p.lifetime);
    float fade = smoothstep(0.0, 0.08, t) * (1.0 - smoothstep(0.80, 1.0, t));
    float flutter = 0.45 + 0.55 * abs(cos(p.tumblePhase));

    float2 corner = kQuadCorners[vertexId];
    float2 scaled = float2(corner.x, corner.y * flutter);
    float cs = cos(p.rotation);
    float sn = sin(p.rotation);
    float2 rot = float2(scaled.x * cs - scaled.y * sn, scaled.x * sn + scaled.y * cs);

    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 ndcCenter = float2(p.pos.x * 2.0 - 1.0, 1.0 - p.pos.y * 2.0);
    float2 ndcOffset = float2((rot.x * p.size * 2.0) / max(aspect, 0.01), rot.y * p.size * 2.0);

    o.position = float4(ndcCenter + ndcOffset, 0.0, 1.0);
    o.localUv  = corner;
    o.alpha    = fade;
    o.flutter  = flutter;
    return o;
}

float4 PSMain(VSOut input) : SV_Target {
    if (input.alpha <= 0.001) discard;

    // Stylized sakura petal with tip notch.
    float2 q = input.localUv * float2(1.25, 1.15);
    float notch = 0.26 * exp(-q.x * q.x * 16.0) * step(0.0, q.y);
    float r = length(float2(q.x * 1.15, q.y + notch));
    float mask = 1.0 - smoothstep(0.72, 0.86, r);
    if (mask <= 0.001) discard;

    // Soft blush gradient from pale core to rose tip.
    float tipGrad = saturate((q.y + 0.8) * 0.65);
    float3 paleCore = lerp(float3(1.0, 0.96, 0.98), tintColor.rgb, 0.35 + 0.65 * tipGrad);
    float3 shaded = paleCore * (0.82 + 0.28 * input.flutter);

    float a = mask * input.alpha * 0.92;
    return float4(shaded * a, a);
}
