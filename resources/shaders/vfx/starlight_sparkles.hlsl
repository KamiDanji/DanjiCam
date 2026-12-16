// Danji Cam — Starlight Sparkles GPU effect (HLSL SM 5.0, Direct3D 11).
// Simulates 4-point anime twinkle stars anchored to hands, face, or screen.

struct SparkleParticle {
    float2 pos;
    float2 vel;
    float  age;
    float  lifetime;
    float  size;
    float  twinklePhase;
};

cbuffer SparkleParams : register(b0) {
    float4 starColor;
    float2 anchorPos;
    float2 targetSize;
    float  deltaTime;
    float  elapsedTime;
    float  twinkleSpeed;
    uint   targetCount;
    uint   maxParticles;
    uint   frameIndex;
    uint   burstCount;
    uint   resetFlag;
};

uint hashU32(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float rand01(uint seed) {
    return float(hashU32(seed)) * (1.0 / 4294967296.0);
}

RWStructuredBuffer<SparkleParticle> gSparklesRW : register(u0);

[numthreads(64, 1, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID) {
    uint idx = dispatchThreadId.x;
    if (idx >= maxParticles) return;

    SparkleParticle p = gSparklesRW[idx];
    if (resetFlag != 0u) {
        p.lifetime = 0.0;
        p.age = 0.0;
        if (burstCount == 0u) {
            gSparklesRW[idx] = p;
            return;
        }
    }

    if (p.lifetime > 0.0) {
        p.age += deltaTime;
        if (p.age >= p.lifetime) {
            p.lifetime = 0.0;
        } else {
            p.pos += p.vel * deltaTime;
            p.vel *= max(0.0, 1.0 - 2.0 * deltaTime);
        }
    }

    if (p.lifetime <= 0.0 && idx < targetCount) {
        uint seed = idx * 3571u + frameIndex * 6151u + 43u;
        bool spawn = (burstCount > 0u && idx < burstCount) || (rand01(seed) < saturate(deltaTime * 1.8));
        if (spawn) {
            float r0 = rand01(seed + 1u);
            float r1 = rand01(seed + 2u);
            float r2 = rand01(seed + 3u);
            float r3 = rand01(seed + 4u);
            float angle = r0 * 6.2831853;
            float dist  = 0.03 + r1 * 0.24;
            p.pos          = anchorPos + float2(cos(angle) * dist, sin(angle) * dist * 0.85);
            p.vel          = float2(cos(angle), sin(angle)) * (0.02 + r2 * 0.06);
            p.age          = 0.0;
            p.lifetime     = 0.7 + r3 * 1.2;
            p.size         = 0.018 + r2 * 0.024;
            p.twinklePhase = r0 * 6.2831853;
        }
    }

    gSparklesRW[idx] = p;
}

StructuredBuffer<SparkleParticle> gSparkles : register(t0);

struct VSOut {
    float4 position : SV_Position;
    float2 localUv  : TEXCOORD0;
    float  alpha    : TEXCOORD1;
};

static const float2 kQuadCorners[6] = {
    float2(-1.0, -1.0), float2( 1.0, -1.0), float2(-1.0,  1.0),
    float2(-1.0,  1.0), float2( 1.0, -1.0), float2( 1.0,  1.0)
};

VSOut VSMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID) {
    VSOut o;
    SparkleParticle p = gSparkles[instanceId];
    if (p.lifetime <= 0.0 || p.age >= p.lifetime) {
        o.position = float4(2.0, 2.0, 0.0, 1.0);
        o.localUv  = float2(0.0, 0.0);
        o.alpha    = 0.0;
        return o;
    }

    float t = saturate(p.age / p.lifetime);
    float env = sin(t * 3.14159265);
    float twinkle = 0.55 + 0.45 * sin(elapsedTime * twinkleSpeed * 6.0 + p.twinklePhase);
    float scale = p.size * (0.4 + 0.6 * env) * twinkle;

    float2 corner = kQuadCorners[vertexId];
    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 ndcCenter = float2(p.pos.x * 2.0 - 1.0, 1.0 - p.pos.y * 2.0);
    float2 ndcOffset = float2((corner.x * scale * 2.0) / max(aspect, 0.01), corner.y * scale * 2.0);

    o.position = float4(ndcCenter + ndcOffset, 0.0, 1.0);
    o.localUv  = corner;
    o.alpha    = env * twinkle;
    return o;
}

float4 PSMain(VSOut input) : SV_Target {
    if (input.alpha <= 0.001) discard;

    float2 p = abs(input.localUv);
    // Sharp 4-point anime star rays + glowing core.
    float crossRay = exp(-p.x * 11.0) * exp(-p.y * 2.2) + exp(-p.y * 11.0) * exp(-p.x * 2.2);
    float core     = exp(-dot(p, p) * 14.0);
    float energy   = saturate(crossRay * 0.85 + core * 1.15);

    float3 rgb = lerp(starColor.rgb, float3(1.0, 0.99, 0.95), core) * (1.35 * energy);
    float alpha = saturate(energy * input.alpha);
    return float4(rgb * input.alpha, alpha);
}
