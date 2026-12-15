// Danji Cam — Face-Anchored Anime Sweatdrop GPU effect (HLSL SM 5.0, Direct3D 11).
// Classic glossy comic teardrop at the upper-right temple, tilted with head roll.

cbuffer SweatdropParams : register(b0) {
    float4 dropColor;
    float2 anchorPos;
    float2 targetSize;
    float  elapsedTime;
    float  size;
    float  bobSpeed;
    float  intensity;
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

    float s = max(size, 0.03);
    float bob = sin(elapsedTime * bobSpeed * 2.4) * 0.012;
    // Offset to upper-right temple of the face
    float2 local = (rel - float2(s * 1.45, -s * 0.95 + bob)) / s;

    // Teardrop shape: narrow point at top (y = -0.9), plump bulb at bottom (y = +0.55)
    float taper = saturate((local.y + 0.95) / 1.55);
    float halfWidth = 0.56 * pow(taper, 0.72) * sqrt(max(0.0, 1.0 - max(0.0, local.y - 0.35) * 1.6));
    float dBulb = length(local - float2(0.0, 0.25)) - 0.52;
    float dSide = abs(local.x) - halfWidth;
    float inY = max(-local.y - 0.92, local.y - 0.77);
    float sdf = (local.y > 0.25) ? dBulb : max(dSide, inY);

    float fillMask = (1.0 - smoothstep(-0.04, 0.02, sdf));
    float outlineMask = (1.0 - smoothstep(-0.02, 0.07, abs(sdf))) * smoothstep(-0.12, 0.0, sdf + 0.06);

    // Glossy gradient + white crescent highlight
    float grad = saturate(0.45 + 0.55 * (local.y + 0.6));
    float spec = exp(-dot(local - float2(-0.16, 0.15), local - float2(-0.16, 0.15)) * 28.0) * fillMask;

    float3 fillRgb = lerp(float3(0.95, 0.98, 1.0), dropColor.rgb, grad) + float3(0.8, 0.9, 1.0) * spec;
    float3 inkRgb  = float3(0.08, 0.14, 0.24);
    float3 rgb = lerp(fillRgb, inkRgb, saturate(outlineMask * 0.85));

    float alpha = saturate(max(fillMask, outlineMask) * intensity);
    return float4(rgb * alpha, alpha);
}
