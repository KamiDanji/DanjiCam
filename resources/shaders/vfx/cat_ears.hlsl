// Danji Cam — Face-Anchored Kawaii Anime Cat Ears GPU effect (HLSL SM 5.0, Direct3D 11).
// Soft dark outer ears + pink inner triangles floating above the tracked head with wiggle.

cbuffer CatEarsParams : register(b0) {
    float4 outerColor;
    float4 innerColor;
    float2 anchorPos;
    float2 targetSize;
    float  elapsedTime;
    float  earScale;
    float  wiggleBoost;
    float  headRollRad;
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

float sdTriangle(float2 p, float2 p0, float2 p1, float2 p2) {
    float2 e0 = p1 - p0, e1 = p2 - p1, e2 = p0 - p2;
    float2 v0 = p - p0,  v1 = p - p1,  v2 = p - p2;
    float2 pq0 = v0 - e0 * saturate(dot(v0, e0) / max(dot(e0, e0), 1e-5));
    float2 pq1 = v1 - e1 * saturate(dot(v1, e1) / max(dot(e1, e1), 1e-5));
    float2 pq2 = v2 - e2 * saturate(dot(v2, e2) / max(dot(e2, e2), 1e-5));
    float s = sign(e0.x * e2.y - e0.y * e2.x);
    float2 d = min(min(float2(dot(pq0, pq0), s * (v0.x * e0.y - v0.y * e0.x)),
                       float2(dot(pq1, pq1), s * (v1.x * e1.y - v1.y * e1.x))),
                   float2(dot(pq2, pq2), s * (v2.x * e2.y - v2.y * e2.x)));
    return -sqrt(d.x) * sign(d.y);
}

float4 evalEar(float2 p, float side, float wiggle) {
    // Rotate ear slightly outward + smile-reactive wiggle
    float tilt = side * (0.24 + wiggle * 0.14);
    float cs = cos(tilt);
    float sn = sin(tilt);
    float2 q = float2(p.x * cs - p.y * sn, p.x * sn + p.y * cs);

    float dOuter = sdTriangle(q, float2(-0.55, 0.45), float2(0.55, 0.45), float2(0.0, -0.78)) - 0.10;
    float dInner = sdTriangle(q, float2(-0.30, 0.36), float2(0.30, 0.36), float2(0.0, -0.42)) - 0.05;

    float outerMask = 1.0 - smoothstep(-0.02, 0.03, dOuter);
    float innerMask = 1.0 - smoothstep(-0.02, 0.03, dInner);
    float rimLight  = exp(-abs(dOuter) * 26.0) * outerMask * 0.25;

    float3 col = lerp(outerColor.rgb, innerColor.rgb, innerMask) + float3(0.95, 0.90, 1.0) * rimLight;
    return float4(col * outerMask, outerMask);
}

float4 PSMain(VSOut input) : SV_Target {
    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 rel = input.uv - anchorPos;
    rel.x *= aspect;

    // Rotate into head-aligned space
    float cs = cos(-headRollRad);
    float sn = sin(-headRollRad);
    rel = float2(rel.x * cs - rel.y * sn, rel.x * sn + rel.y * cs);

    float s = max(earScale, 0.04);
    float wiggle = sin(elapsedTime * 5.2) * (0.18 + wiggleBoost * 0.85);

    float2 leftPos  = (rel - float2(-s * 1.15, -s * 1.65)) / s;
    float2 rightPos = (rel - float2( s * 1.15, -s * 1.65)) / s;

    float4 earL = evalEar(leftPos, -1.0, wiggle);
    float4 earR = evalEar(rightPos, 1.0, wiggle);

    float alpha = saturate(earL.a + earR.a);
    float3 rgb  = earL.rgb + earR.rgb;
    return float4(rgb, alpha);
}
