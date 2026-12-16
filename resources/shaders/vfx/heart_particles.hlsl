// Danji Cam — Heart Particles GPU effect (HLSL SM 5.0, Direct3D 11).
// Simulates up to 512 anime-inspired glowing hearts on the GPU and renders
// instanced SDF quads into an RGBA16F premultiplied-alpha render target.

struct HeartParticle {
    float2 pos;          // Normalized [0, 1] screen space (y down)
    float2 vel;          // Normalized units per second
    float  age;          // Seconds since spawn
    float  lifetime;     // Total lifetime in seconds (<= 0 means dead)
    float  size;         // Base radius in normalized height units
    float  rotation;     // Radians
    float  spin;         // Radians per second
    float  swayPhase;    // Phase offset for horizontal sine drift
    float  colorMix;     // [0, 1] blend between primary and secondary color
    float  pad;
};

cbuffer HeartSimParams : register(b0) {
    float4 primaryColor;      // Linear RGB + unused A
    float4 secondaryColor;    // Linear RGB + unused A
    float2 anchorPos;         // Normalized [0, 1] emission origin
    float2 targetSize;        // Output target dimensions in pixels
    float  deltaTime;         // Clamped frame delta in seconds
    float  elapsedTime;       // Total elapsed time in seconds
    float  emissionRate;      // Continuous particles per second
    float  baseSize;          // Base heart radius (normalized height)
    float  riseSpeed;         // Upward buoyancy speed
    float  spread;            // Emission horizontal spread
    float  glowIntensity;     // HDR bloom/glow multiplier (>1 for RGBA16F headroom)
    float  swayAmplitude;     // Horizontal anime float sway
    uint   maxParticles;      // Quality-tier cap (64 / 192 / 512)
    uint   frameIndex;        // Monotonic frame counter for RNG
    uint   burstCount;        // >0 on the frame a one-shot trigger fires
    uint   resetFlag;         // 1 to clear all particles
};

// Deterministic PCG-style hash for GPU particle randomness (zero CPU readbacks).
uint hashU32(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float rand01(uint seed) {
    return float(hashU32(seed)) * (1.0 / 4294967296.0);
}

// ---- Compute Shader: GPU particle simulation -------------------------------
RWStructuredBuffer<HeartParticle> gParticlesRW : register(u0);

[numthreads(64, 1, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID) {
    uint idx = dispatchThreadId.x;
    if (idx >= maxParticles) {
        return;
    }

    HeartParticle p = gParticlesRW[idx];

    if (resetFlag != 0u) {
        p.lifetime = 0.0;
        p.age      = 0.0;
        if (burstCount == 0u) {
            gParticlesRW[idx] = p;
            return;
        }
    }

    // Advance living particle.
    if (p.lifetime > 0.0) {
        p.age += deltaTime;
        if (p.age >= p.lifetime) {
            p.lifetime = 0.0;
        } else {
            float sway = sin(elapsedTime * 3.2 + p.swayPhase) * swayAmplitude;
            p.pos.x += (p.vel.x + sway) * deltaTime;
            p.pos.y += p.vel.y * deltaTime;
            // Gentle upward buoyancy acceleration and horizontal air drag.
            p.vel.x *= max(0.0, 1.0 - 1.4 * deltaTime);
            p.vel.y -= riseSpeed * 0.35 * deltaTime;
            p.rotation += p.spin * deltaTime;
        }
    }

    // Respawn dead slots via continuous emission probability or burst trigger.
    if (p.lifetime <= 0.0) {
        uint seed = idx * 1973u + frameIndex * 9277u + 17u;
        bool shouldSpawn = false;
        bool isBurst = false;

        if (burstCount > 0u && idx < burstCount) {
            shouldSpawn = true;
            isBurst = true;
        } else if (emissionRate > 0.0 && maxParticles > 0u) {
            float spawnProb = saturate((emissionRate * deltaTime) / float(maxParticles));
            if (rand01(seed) < spawnProb) {
                shouldSpawn = true;
            }
        }

        if (shouldSpawn) {
            float r0 = rand01(seed + 1u);
            float r1 = rand01(seed + 2u);
            float r2 = rand01(seed + 3u);
            float r3 = rand01(seed + 4u);
            float r4 = rand01(seed + 5u);
            float r5 = rand01(seed + 6u);

            float angle = (r0 - 0.5) * 6.2831853;
            float radial = isBurst ? (0.04 + r1 * 0.18) : (r1 * spread);

            p.pos.x = anchorPos.x + (isBurst ? cos(angle) * 0.02 : (r0 - 0.5) * spread);
            p.pos.y = anchorPos.y + (isBurst ? sin(angle) * 0.02 : (r1 - 0.5) * spread * 0.35);

            if (isBurst) {
                p.vel.x = cos(angle) * radial * 1.4;
                p.vel.y = sin(angle) * radial * 1.2 - riseSpeed * (0.6 + 0.6 * r2);
            } else {
                p.vel.x = (r2 - 0.5) * 0.10;
                p.vel.y = -riseSpeed * (0.7 + 0.6 * r3);
            }

            p.age       = 0.0;
            p.lifetime  = 1.4 + r4 * 1.8;
            p.size      = baseSize * (0.65 + r5 * 0.85);
            p.rotation  = (r2 - 0.5) * 0.55;
            p.spin      = (r3 - 0.5) * 1.1;
            p.swayPhase = r0 * 6.2831853;
            p.colorMix  = r5;
            p.pad       = 0.0;
        }
    }

    gParticlesRW[idx] = p;
}

// ---- Vertex & Pixel Shaders: Instanced SDF Anime Hearts --------------------
StructuredBuffer<HeartParticle> gParticles : register(t0);

struct VSOut {
    float4 position : SV_Position;
    float2 localUv  : TEXCOORD0;  // [-1, 1] quad coordinates
    float  alpha    : TEXCOORD1;
    float  colorMix : TEXCOORD2;
};

static const float2 kQuadCorners[6] = {
    float2(-1.0, -1.0),
    float2( 1.0, -1.0),
    float2(-1.0,  1.0),
    float2(-1.0,  1.0),
    float2( 1.0, -1.0),
    float2( 1.0,  1.0)
};

VSOut VSMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID) {
    VSOut o;
    HeartParticle p = gParticles[instanceId];

    if (p.lifetime <= 0.0 || p.age >= p.lifetime) {
        o.position = float4(2.0, 2.0, 0.0, 1.0);  // Off-screen degenerate
        o.localUv  = float2(0.0, 0.0);
        o.alpha    = 0.0;
        o.colorMix = 0.0;
        return o;
    }

    float t = saturate(p.age / p.lifetime);
    // Snappy anime pop-in and smooth fade-out.
    float popIn   = smoothstep(0.0, 0.12, t);
    float fadeOut = 1.0 - smoothstep(0.65, 1.0, t);
    float pulse   = 1.0 + 0.08 * sin(p.age * 7.5 + p.swayPhase);
    float scale   = p.size * (0.55 + 0.45 * popIn) * pulse;

    float2 corner = kQuadCorners[vertexId];
    float  cs     = cos(p.rotation);
    float  sn     = sin(p.rotation);
    float2 rot    = float2(corner.x * cs - corner.y * sn,
                           corner.x * sn + corner.y * cs);

    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 ndcCenter = float2(p.pos.x * 2.0 - 1.0, 1.0 - p.pos.y * 2.0);
    float2 ndcOffset = float2((rot.x * scale * 2.0) / max(aspect, 0.01),
                              rot.y * scale * 2.0);

    o.position = float4(ndcCenter + ndcOffset, 0.0, 1.0);
    o.localUv  = corner;
    o.alpha    = popIn * fadeOut;
    o.colorMix = p.colorMix;
    return o;
}

// Signed distance to a classic anime heart centered in [-1, 1]^2 (y up).
float sdHeart(float2 p) {
    p.x = abs(p.x);
    p.y += 0.55;
    float result = 0.0;
    if (p.y + p.x > 1.0) {
        result = length(p - float2(0.25, 0.75)) - 0.35355339;
    } else {
        float2 a = p - float2(0.0, 1.0);
        float2 b = p - 0.5 * max(p.x + p.y, 0.0);
        float d2 = min(dot(a, a), dot(b, b));
        result = sqrt(d2) * sign(p.x - p.y);
    }
    return result;
}

float4 PSMain(VSOut input) : SV_Target {
    if (input.alpha <= 0.001) {
        discard;
    }

    // Scale UV slightly so soft outer glow fits inside the quad without clipping.
    float2 q = input.localUv * 1.45;
    float  d = sdHeart(q);

    // Anti-aliased heart fill + soft anime rim glow.
    float fillMask = 1.0 - smoothstep(-0.03, 0.03, d);
    float halo     = exp(-max(d, 0.0) * 5.2) * 0.55;

    // Glossy anime specular highlight on the upper-left lobe.
    float2 specPos = q - float2(-0.24, 0.14);
    float  spec    = exp(-dot(specPos, specPos) * 18.0) * fillMask * 0.85;

    float3 baseRgb = lerp(primaryColor.rgb, secondaryColor.rgb, input.colorMix);
    float3 hdrRgb  = baseRgb * (fillMask + halo * glowIntensity)
                   + float3(1.0, 0.96, 0.98) * spec * (0.6 + 0.4 * glowIntensity);

    float alpha = saturate((fillMask + halo * 0.65) * input.alpha);
    // Premultiplied alpha in linear RGBA16F space (docs/api/vfx.md).
    return float4(hdrRgb * input.alpha, alpha);
}
