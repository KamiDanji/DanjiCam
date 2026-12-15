// Danji Cam — colour conversion and scaling (gpu::ColorConverter, ADR-0003).
// Working format: linear RGB. Camera and output YUV carry sRGB-like (BT.709) transfer.

cbuffer Convert : register(b0) {
    float4 uvRect;       // xy: source uv offset, zw: scale. srcUV = xy + uv * zw
    float4 yuvRange;     // x: Y offset, y: Y scale, z: chroma offset, w: chroma scale
    float4 yuvToRgb;     // x: Cr->R, y: Cb->G, z: Cr->G, w: Cb->B
    float4 footprint;    // xy: one target pixel in source uv; z: 1 = 4-tap supersample
};

Texture2D<float>  planeY  : register(t0);
Texture2D<float2> planeUV : register(t1);
Texture2D<float4> image   : register(t0);
SamplerState      linearClamp : register(s0);

struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut VSFullscreen(uint id : SV_VertexID) {
    VSOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float3 srgbToLinear(float3 c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }
float3 linearToSrgb(float3 c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055; }

bool outside(float2 uv) { return any(uv < 0) || any(uv > 1); }

float3 yuvSample(float2 uv) {
    float y = (planeY.Sample(linearClamp, uv) - yuvRange.x) * yuvRange.y;
    float2 c = (planeUV.Sample(linearClamp, uv) - yuvRange.z) * yuvRange.w;  // (Cb, Cr)
    return float3(y + yuvToRgb.x * c.y, y - yuvToRgb.y * c.x - yuvToRgb.z * c.y, y + yuvToRgb.w * c.x);
}

// Camera NV12 -> linear RGB, scaled into the target.
float4 PSNv12ToRgb(VSOut i) : SV_Target {
    float2 uv = uvRect.xy + i.uv * uvRect.zw;
    if (outside(uv)) return float4(0, 0, 0, 1);
    float3 rgb;
    if (footprint.z > 0) {
        float2 d = footprint.xy * 0.25;
        rgb = (yuvSample(uv + float2(-d.x, -d.y)) + yuvSample(uv + float2(d.x, -d.y)) +
               yuvSample(uv + float2(-d.x, d.y)) + yuvSample(uv + float2(d.x, d.y))) * 0.25;
    } else {
        rgb = yuvSample(uv);
    }
    return float4(srgbToLinear(saturate(rgb)), 1);
}

// Linear RGB -> target. An _SRGB render target encodes on write.
float4 PSBlit(VSOut i) : SV_Target {
    float2 uv = uvRect.xy + i.uv * uvRect.zw;
    if (outside(uv)) return float4(0, 0, 0, 1);
    if (footprint.z > 0) {
        float2 d = footprint.xy * 0.25;
        return (image.Sample(linearClamp, uv + float2(-d.x, -d.y)) + image.Sample(linearClamp, uv + float2(d.x, -d.y)) +
                image.Sample(linearClamp, uv + float2(-d.x, d.y)) + image.Sample(linearClamp, uv + float2(d.x, d.y))) * 0.25;
    }
    return image.Sample(linearClamp, uv);
}

// Linear RGB -> BT.709 limited-range NV12, one pass per plane (R8 and R8G8 targets).
static const float3 kLuma709 = float3(0.2126, 0.7152, 0.0722);

float PSRgbToY(VSOut i) : SV_Target {
    float3 c = linearToSrgb(saturate(image.Sample(linearClamp, i.uv).rgb));
    return (16 + 219 * dot(c, kLuma709)) / 255.0;
}

// The chroma target is half size: one bilinear sample at its pixel centre averages 2x2 source pixels.
float2 PSRgbToUV(VSOut i) : SV_Target {
    float3 c = linearToSrgb(saturate(image.Sample(linearClamp, i.uv).rgb));
    float y = dot(c, kLuma709);
    return float2(128 + 224 * (c.b - y) / 1.8556, 128 + 224 * (c.r - y) / 1.5748) / 255.0;
}

// "Camera unavailable": dark slate with a crossed-out camera, so viewers see a
// deliberate frame rather than a frozen one (ARCHITECTURE §10).
float boxDist(float2 p, float2 halfSize) {
    float2 d = abs(p) - halfSize;
    return length(max(d, 0)) + min(max(d.x, d.y), 0);
}

float4 PSUnavailable(VSOut i) : SV_Target {
    float aspect = footprint.y / footprint.x;  // target width / height
    float2 p = (i.uv - 0.5) * float2(aspect, 1) * 6;  // icon about 1/6 of the height
    float3 bg = lerp(float3(0.018, 0.020, 0.028), float3(0.004, 0.004, 0.006), saturate(length(i.uv - 0.5) * 1.4));
    float body = boxDist(p - float2(-0.15, 0), float2(0.55, 0.38)) - 0.08;
    float lens = boxDist(p - float2(0.62, 0), float2(0.16, 0.24) * float2(1, 1 - abs(p.y) * 0.2)) - 0.03;
    float icon = abs(min(body, lens)) - 0.035;                         // outline
    float2 dir = normalize(float2(1, -0.8));
    float slash = max(abs(dot(p, float2(-dir.y, dir.x))) - 0.05, abs(dot(p, dir)) - 0.95);
    float shape = min(icon, slash);
    float px = 6.0 * footprint.y;                                       // one pixel in p units
    float alpha = 1 - smoothstep(-px, px, shape);
    return float4(lerp(bg, float3(0.16, 0.17, 0.20), alpha), 1);
}
