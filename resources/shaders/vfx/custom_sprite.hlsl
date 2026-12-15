// Danji Cam — Custom Sprite Overlay GPU effect (HLSL SM 5.0, Direct3D 11, FR-13).
// Samples a user-imported texture (t0, resolved via IAssetResolver) anchored to
// Face, Hands, BodyJoint, or Screen with bobbing, rotation, and tint.

Texture2D<float4> gSpriteTex   : register(t0);
SamplerState      gLinearClamp : register(s0);

cbuffer SpriteParams : register(b0) {
    float4 tintColor;
    float2 anchorPos;
    float2 targetSize;
    float  scale;
    float  rotationRad;
    float  bobAmplitude;
    float  elapsedTime;
    uint   hasTexture;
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
    if (hasTexture == 0u || scale <= 0.001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 center = anchorPos + float2(0.0, sin(elapsedTime * 3.0) * bobAmplitude);

    float2 d = input.uv - center;
    d.x *= aspect;

    float cs = cos(-rotationRad);
    float sn = sin(-rotationRad);
    float2 rot = float2(d.x * cs - d.y * sn, d.x * sn + d.y * cs);

    float2 spriteUv = (rot / max(scale, 0.001)) + float2(0.5, 0.5);
    if (spriteUv.x < 0.0 || spriteUv.x > 1.0 || spriteUv.y < 0.0 || spriteUv.y > 1.0) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float4 texel = gSpriteTex.Sample(gLinearClamp, spriteUv);
    float3 rgb   = texel.rgb * tintColor.rgb;
    float  alpha = saturate(texel.a);
    return float4(rgb * alpha, alpha);
}
