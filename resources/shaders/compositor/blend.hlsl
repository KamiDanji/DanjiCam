// Compositor (M3.1): blends one premultiplied layer onto the scene below.
// Linear RGBA16F in and out; same size, so texels are loaded, not sampled.

struct VSOut {
    float4 pos : SV_Position;
};

VSOut VSFullscreen(uint id : SV_VertexID) {
    VSOut o;
    const float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

Texture2D<float4> below : register(t0);
Texture2D<float4> layer : register(t1);

cbuffer BlendConstants : register(b0) {
    float opacity;
    uint  mode;  // vfx::BlendMode: Normal, Add, Screen, Multiply, Overlay
    float2 pad;
};

float overlay(float b, float l) { return b < 0.5 ? 2 * b * l : 1 - 2 * (1 - b) * (1 - l); }

float4 PSBlend(VSOut i) : SV_Target {
    const int3   p = int3(i.pos.xy, 0);
    const float3 b = below.Load(p).rgb;
    const float4 l = layer.Load(p) * opacity;  // premultiplied
    float3 r;
    switch (mode) {
        case 1: r = b + l.rgb; break;                            // Add
        case 2: r = b + l.rgb - saturate(b) * l.rgb; break;     // Screen: 1 - (1 - b)(1 - l)
        case 3: r = b * (1 - l.a) + b * l.rgb; break;           // Multiply
        case 4: {                                               // Overlay
            const float3 lu = l.a > 0 ? l.rgb / l.a : 0;
            const float3 sb = saturate(b);
            const float3 o = float3(overlay(sb.r, lu.r), overlay(sb.g, lu.g), overlay(sb.b, lu.b));
            r = lerp(b, o, l.a);
            break;
        }
        default: r = b * (1 - l.a) + l.rgb; break;              // Normal (source over)
    }
    return float4(max(r, 0), 1);
}
