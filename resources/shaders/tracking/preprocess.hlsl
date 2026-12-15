// Danji Cam — tracking preprocessing (M2): one model input from the Clean frame.
//
// Samples a region of interest of the linear-light RGBA16F Clean frame through an
// affine map (crop, scale, rotation), encodes it to sRGB like the 8-bit images the
// models were trained on, normalizes, and writes a float NHWC tensor.
//
// The tensor is stored in an R32_FLOAT texture used as a flat array of 64 floats
// per row: element i sits at texel (i % 64, i / 64). Rows are then exactly 256
// bytes, so the copy into the execution provider's linear buffer is dense and
// aligned for any model size (D3D12 requires 256-byte row pitches; P5b).

Texture2D<float4>   source : register(t0);
SamplerState        linearBorder : register(s0);  // clamp-to-border, black
RWTexture2D<float>  tensor : register(u0);

cbuffer Preprocess : register(b0) {
    // Source UV of tensor pixel centre (x + 0.5, y + 0.5):
    // uv = row0.xy * px + row0.z ... written as two rows of a 2x3 matrix.
    float4 uvFromPixelX;   // xyz: u = dot(xyz, float3(px, py, 1))
    float4 uvFromPixelY;   // xyz: v = dot(xyz, float3(px, py, 1))
    float4 normalize;      // x: scale, y: offset (value = srgb * scale + offset)
    uint2  size;           // tensor width, height
    uint2  pad;
};

static const uint kRowFloats = 64;

float3 linearToSrgb(float3 c) {
    c = saturate(c);
    return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

[numthreads(8, 8, 1)]
void CSPreprocess(uint3 id : SV_DispatchThreadID) {
    if (id.x >= size.x || id.y >= size.y) return;
    const float3 p = float3(id.x + 0.5, id.y + 0.5, 1.0);
    const float2 uv = float2(dot(uvFromPixelX.xyz, p), dot(uvFromPixelY.xyz, p));
    const float3 rgb = linearToSrgb(source.SampleLevel(linearBorder, uv, 0).rgb) * normalize.x + normalize.y;
    const uint base = (id.y * size.x + id.x) * 3;
    [unroll] for (uint c = 0; c < 3; ++c) {
        const uint i = base + c;
        tensor[uint2(i % kRowFloats, i / kRowFloats)] = rgb[c];
    }
}
