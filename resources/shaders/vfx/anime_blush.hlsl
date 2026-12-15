// Danji Cam — Kawaii Anime Cheek Blush GPU effect (HLSL SM 5.0, Direct3D 11).
// Face-anchored soft rosy blush ovals with optional diagonal anime hash lines.

cbuffer BlushParams : register(b0) {
    float4 blushColor;
    float2 anchorPos;
    float2 targetSize;
    float  intensity;
    float  cheekSpread;
    uint   showLines;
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

float cheekContribution(float2 d, float2 radii, uint linesFlag) {
    float2 q = d / max(radii, float2(0.001, 0.001));
    float r2 = dot(q, q);
    float oval = exp(-r2 * 2.2);

    float lineBoost = 0.0;
    if (linesFlag != 0u && r2 < 0.85) {
        // Diagonal anime blush hatch lines inside the cheek oval.
        float diag = (q.x * 2.6 + q.y * 1.4);
        float stripe = 1.0 - smoothstep(0.10, 0.22, abs(frac(diag) - 0.5));
        float innerMask = 1.0 - smoothstep(0.35, 0.85, r2);
        lineBoost = stripe * innerMask * 0.55;
    }
    return saturate(oval * 0.72 + lineBoost);
}

float4 PSMain(VSOut input) : SV_Target {
    float aspect = targetSize.y > 0.0 ? (targetSize.x / targetSize.y) : (16.0 / 9.0);
    float2 rel = input.uv - anchorPos;
    rel.x *= aspect;

    // Rotate into head-aligned space so cheek blush tilts naturally with head roll.
    float cs = cos(-headRollRad);
    float sn = sin(-headRollRad);
    rel = float2(rel.x * cs - rel.y * sn, rel.x * sn + rel.y * cs);

    // Position left and right cheeks slightly below the face center.
    float2 leftCenter  = float2(-cheekSpread, 0.045);
    float2 rightCenter = float2( cheekSpread, 0.045);
    float2 radii       = float2(cheekSpread * 0.62, cheekSpread * 0.34);

    float cL = cheekContribution(rel - leftCenter, radii, showLines);
    float cR = cheekContribution(rel - rightCenter, radii, showLines);
    float mask = saturate(max(cL, cR) * intensity);

    float3 rgb = blushColor.rgb * mask;
    return float4(rgb, mask);
}
