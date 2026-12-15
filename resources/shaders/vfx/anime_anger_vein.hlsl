// Danji Cam — Face-Anchored Anime Anger Vein (Manga Pop Mark) GPU effect (HLSL SM 5.0, D3D11).
// Classic 4-corner curved manga cross-vein anchored to upper-left forehead, tilted with head roll.

cbuffer AngerVeinParams : register(b0) {
    float4 veinColor;
    float2 anchorPos;
    float2 targetSize;
    float  elapsedTime;
    float  size;
    float  pulseSpeed;
    float  intensity;
    float  headRollRad;
    float  burstBoost;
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

float4 PSMain(VSOut input) : SV_Target {
    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 rel = input.uv - anchorPos;
    rel.x *= aspect;

    // Rotate into head-aligned space
    float cs = cos(-headRollRad);
    float sn = sin(-headRollRad);
    rel = float2(rel.x * cs - rel.y * sn, rel.x * sn + rel.y * cs);

    float pulse = 1.0 + 0.14 * sin(elapsedTime * pulseSpeed * 3.14159) + burstBoost * 0.28;
    float s = max(size, 0.03) * pulse;

    // Offset to upper-left forehead
    float2 local = (rel - float2(-s * 1.45, -s * 1.05)) / s;
    // Slight comic tilt
    float2 p = float2(local.x * 0.96 - local.y * 0.28, local.x * 0.28 + local.y * 0.96);

    // Mirror into first quadrant to form the 4 symmetric inward-curving L-arcs
    float2 q = abs(p);
    float arcDist = abs(length(q - float2(0.72, 0.72)) - 0.56);
    float inBox = max(q.x - 0.78, q.y - 0.78);
    float sdf = max(arcDist - 0.10, inBox);

    float fillMask = 1.0 - smoothstep(-0.02, 0.03, sdf);
    float outlineMask = (1.0 - smoothstep(0.0, 0.06, abs(sdf))) * 0.9;

    float3 rgb = lerp(veinColor.rgb * (1.15 + burstBoost * 0.4), float3(0.18, 0.03, 0.05), outlineMask * 0.7);
    float alpha = saturate(max(fillMask, outlineMask) * intensity);
    return float4(rgb * alpha, alpha);
}
