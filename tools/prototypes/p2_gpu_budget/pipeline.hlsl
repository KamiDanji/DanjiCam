// P2 prototype: a representative 1080p60 frame. Throwaway.
// NV12 camera -> linear working format -> 8 effect passes -> NV12 output.

cbuffer Frame : register(b0) {
    float2 texel;      // 1 / target size
    float  time;
    float  strength;
};

Texture2D<float>  camY   : register(t0);
Texture2D<float2> camUV  : register(t1);
Texture2D<float4> src    : register(t0);
Texture2D<float4> src2   : register(t1);
SamplerState      linearClamp : register(s0);

struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID) {
    VSOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float3 srgbToLinear(float3 c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }
float3 linearToSrgb(float3 c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055; }

// BT.709 limited range NV12 -> linear RGB; bilinear scaling to the target size.
float4 PSConvert(VSOut i) : SV_Target {
    float y = (camY.Sample(linearClamp, i.uv) - 16.0 / 255.0) * (255.0 / 219.0);
    float2 c = (camUV.Sample(linearClamp, i.uv) - 128.0 / 255.0) * (255.0 / 224.0);
    float3 rgb = float3(y + 1.5748 * c.y, y - 0.1873 * c.x - 0.4681 * c.y, y + 1.8556 * c.x);
    return float4(srgbToLinear(saturate(rgb)), 1);
}

static const float kGauss[5] = {0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216};

float4 blur(float2 uv, float2 dir) {
    float4 sum = src.Sample(linearClamp, uv) * kGauss[0];
    [unroll] for (int k = 1; k < 5; ++k) {
        sum += src.Sample(linearClamp, uv + dir * texel * k * 2) * kGauss[k];
        sum += src.Sample(linearClamp, uv - dir * texel * k * 2) * kGauss[k];
    }
    return sum;
}

float4 PSBlurH(VSOut i) : SV_Target { return blur(i.uv, float2(1, 0)); }
float4 PSBlurV(VSOut i) : SV_Target { return blur(i.uv, float2(0, 1)); }

// Glow: bright-pass of the blurred image (src2) added to the scene (src).
float4 PSGlow(VSOut i) : SV_Target {
    float4 scene = src.Sample(linearClamp, i.uv);
    float3 blurred = src2.Sample(linearClamp, i.uv).rgb;
    float3 bright = max(blurred - 0.6, 0) * 2.5;
    return float4(scene.rgb + bright * strength, 1);
}

// Heat-haze style distortion.
float4 PSDistort(VSOut i) : SV_Target {
    float2 offset = float2(sin(i.uv.y * 40 + time * 3), cos(i.uv.x * 35 + time * 2)) * texel * 6;
    return src.Sample(linearClamp, i.uv + offset);
}

float4 PSChromatic(VSOut i) : SV_Target {
    float2 d = (i.uv - 0.5) * texel * 8;
    return float4(src.Sample(linearClamp, i.uv + d).r, src.Sample(linearClamp, i.uv).g,
                  src.Sample(linearClamp, i.uv - d).b, 1);
}

float4 PSGrade(VSOut i) : SV_Target {
    float3 c = src.Sample(linearClamp, i.uv).rgb;
    c = c / (1 + c);                                    // tone map
    float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
    c = lerp(luma.xxx, c, 1.25);                        // saturation
    c = c * float3(1.05, 0.98, 1.08) + float3(0.01, 0, 0.02);
    return float4(c, 1);
}

// Procedural sparkles: ALU-heavy stand-in for a particle layer.
float4 PSSparkles(VSOut i) : SV_Target {
    float3 c = src.Sample(linearClamp, i.uv).rgb;
    float2 p = i.uv / texel;
    float3 add = 0;
    [loop] for (int k = 0; k < 48; ++k) {
        float fk = k;
        float2 center = float2(frac(sin(fk * 12.9898) * 43758.5453), frac(sin(fk * 78.233) * 12543.123)) / texel;
        center.y = fmod(center.y + time * (40 + fk), 1 / texel.y);
        float d = length(p - center);
        add += float3(1, 0.6, 0.8) * (6 / (d * d + 6)) * 0.5;
    }
    return float4(c + add * strength, 1);
}

// Vignette, then composite over the converted camera (src2) by an alpha mask.
float4 PSComposite(VSOut i) : SV_Target {
    float3 fx = src.Sample(linearClamp, i.uv).rgb;
    float3 cam = src2.Sample(linearClamp, i.uv).rgb;
    float v = smoothstep(0.9, 0.3, length(i.uv - 0.5));
    float mask = smoothstep(0.2, 0.8, i.uv.x);
    return float4(lerp(cam, fx * v, mask), 1);
}

// Output: linear -> sRGB -> BT.709 limited NV12.
float PSOutputY(VSOut i) : SV_Target {
    float3 c = linearToSrgb(saturate(src.Sample(linearClamp, i.uv).rgb));
    return (16 + 219 * dot(c, float3(0.2126, 0.7152, 0.0722))) / 255.0;
}

float2 PSOutputUV(VSOut i) : SV_Target {
    float3 c = linearToSrgb(saturate(src.Sample(linearClamp, i.uv).rgb));  // 2x2 box via bilinear
    float y = dot(c, float3(0.2126, 0.7152, 0.0722));
    return float2(128 + 224 * (c.b - y) / 1.8556, 128 + 224 * (c.r - y) / 1.5748) / 255.0;
}
