// Danji Cam — person matte from the selfie_multiclass segmenter (M2.3b).
//
// The segmenter writes logits for 6 classes per pixel (background, hair, body-skin,
// face-skin, clothes, others) into a tensor texture: 64 floats per row, element i
// at (i % 64, i / 64), as in preprocess.hlsl. This pass draws one matte texel per
// segmenter pixel: the probability that the pixel is not background.

Texture2D<float> tensor : register(t0);

cbuffer Matte : register(b0) {
    uint2 size;       // segmenter output width, height (= the matte's size)
    uint  classes;    // channels per pixel
    uint  background; // channel of the background class
};

static const uint kRowFloats = 64;

float logitAt(uint i) { return tensor.Load(int3(i % kRowFloats, i / kRowFloats, 0)); }

float4 VSFullscreen(uint id : SV_VertexID) : SV_Position {
    const float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float PSMatte(float4 pos : SV_Position) : SV_Target {
    const uint2 p = min(uint2(pos.xy), size - 1);
    const uint  base = (p.y * size.x + p.x) * classes;
    // Softmax: P(background) = 1 / sum(exp(l_c - l_bg)).
    const float bg = logitAt(base + background);
    float       sum = 0;
    for (uint c = 0; c < classes; ++c) sum += exp(min(logitAt(base + c) - bg, 60.0));
    return 1.0 - 1.0 / sum;
}
