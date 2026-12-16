#include "include/convert_base.hlsl"

#define LEFT_SUBSAMPLING

Texture2D image : register(t0);
SamplerState def_sampler : register(s0);

cbuffer color_matrix_cbuffer : register(b0) {
    float4 color_vec_y;
    float4 color_vec_u;
    float4 color_vec_v;
    float2 range_y;
    float2 range_uv;
};

#include "include/base_vs_types.hlsl"

// Exact 12-tap Linear-Light Lanczos-3 2:1 kernel (bit-identical to y_ps so Tri3C
// branch hints never disagree with y_ps on sharp saturated color edges).
static const float kL3[12] = {
     0.0036891354,  0.0150561427, -0.0339986315, -0.0666373178,
     0.1355052841,  0.4463853870,  0.4463853870,  0.1355052841,
    -0.0666373178, -0.0339986315,  0.0150561427,  0.0036891354
};

// Exact IEC 61966-2-1 piecewise sRGB <-> Linear-Light transfer (matches y_ps)
float3 srgbToLin3(float3 c) {
    c = saturate(c);
    float3 lo = c * (1.0 / 12.92);
    float3 hi = pow((c + 0.055) * (1.0 / 1.055), 2.4);
    return (c <= 0.04045) ? lo : hi;
}

float3 linToSrgb3(float3 c) {
    c = saturate(c);
    float3 lo = 12.92 * c;
    float3 hi = 1.055 * pow(c, 1.0 / 2.4) - 0.055;
    return (c <= 0.0031308) ? lo : hi;
}

// Shadow-warped RGB matching y_ps so Tri3C Sparse-DZ branch hints align identically
float3 sqrtRgbFwd(float3 c) {
    return saturate((sqrt(saturate(c) + 0.01) - 0.1) * 1.10498756);
}

// Sparse dead-zoned branch hint for Tri(3 * c01):
// Exact flat 0.5 everywhere in [0.38, 0.62] (~90% of game pixels -> ~0 bits in HEVC),
// smooth ramps to 0.0 below 1/3 and 1.0 above 2/3 for saturated pixels.
float sparseHint3(float c01) {
    if (c01 < 0.5) {
        return saturate((c01 - 0.25) * (1.0 / 0.13)) * 0.5;
    }
    return 0.5 + saturate((c01 - 0.62) * (1.0 / 0.13)) * 0.5;
}

float2 main_ps(vertex_t input) : SV_Target
{
    uint srcW, srcH;
    image.GetDimensions(srcW, srcH);

    // 6-Plane Sparse-DZ Polyphase Folded BT.709 YCbCr (active ONLY on 1:1 2560x1440):
    // Packs 4 motion-aligned 640x360 polyphase sub-grids directly underneath the
    // 4 1280x720 Y-plane quadrants so HEVC MV/2 motion compensation matches 1:1.
    float dx = abs(abs(ddx(input.tex_right_left_center.x)) * 1280.0 - 1.0);
    float dy = abs(abs(ddy(input.tex_right_left_center.z)) * 720.0 - 1.0);
    if (srcW == 2560u && srcH == 1440u && dx < 0.05 && dy < 0.05) {
        int2 p = int2(input.viewpoint_pos.xy);
        int qx = (p.x >= 640) ? ((p.x - 640) * 2 + 1) : (p.x * 2);
        int qy = (p.y >= 360) ? ((p.y - 360) * 2 + 1) : (p.y * 2);
        int bx = qx * 2;
        int by = qy * 2;

        // Exact 12x12 Linear-Light Lanczos-3 downsample (bit-identical to y_ps; runs at
        // 1280x720 = 1/4 pixel count of y_ps, eliminating sharp-edge Tri3C branch flips).
        float3 lin = float3(0.0, 0.0, 0.0);
        [loop]
        for (int ty = 0; ty < 12; ++ty) {
            int sy = clamp(by + ty - 5, 0, 1439);
            float3 rowAcc = float3(0.0, 0.0, 0.0);
            [loop]
            for (int tx = 0; tx < 12; ++tx) {
                int sx = clamp(bx + tx - 5, 0, 2559);
                rowAcc += srgbToLin3(image.Load(int3(sx, sy, 0)).rgb) * kL3[tx];
            }
            lin += rowAcc * kL3[ty];
        }
        float3 rgb = sqrtRgbFwd(linToSrgb3(lin));
        float yVal = saturate(0.2126 * rgb.r + 0.7152 * rgb.g + 0.0722 * rgb.b);
        float cb01 = saturate((rgb.b - yVal) * (1.0 / 1.8556) + 0.5);
        float cr01 = saturate((rgb.r - yVal) * (1.0 / 1.5748) + 0.5);

        float hu = sparseHint3(cb01);
        float hv = sparseHint3(cr01);
        // Scale normalized [0,1] hints into Sunshine's native color_vec code space
        // (works identically for 8-bit/10-bit and Full/Limited range: color_vec_u.z
        // and color_vec_v.x hold exact +half_span, .w holds exact neutral midpoint).
        float u = (hu - 0.5) * (2.0 * color_vec_u.z) + color_vec_u.w;
        float v = (hv - 0.5) * (2.0 * color_vec_v.x) + color_vec_v.w;
        // Round to exact nearest 10-bit/8-bit code before P010 scaling to eliminate >>6 truncation bias
        if (range_uv.x < 0.5) { u = round(u); v = round(v); }
        return float2(u, v) * range_uv.x + range_uv.y;
    }

    float3 rgb_left = image.Sample(def_sampler, input.tex_right_left_center.xz).rgb;
    float3 rgb_right = image.Sample(def_sampler, input.tex_right_left_center.yz).rgb;
    float3 rgb = CONVERT_FUNCTION((rgb_left + rgb_right) * 0.5);

    float u = dot(color_vec_u.xyz, rgb) + color_vec_u.w;
    float v = dot(color_vec_v.xyz, rgb) + color_vec_v.w;

    u = u * range_uv.x + range_uv.y;
    v = v * range_uv.x + range_uv.y;

    return float2(u, v);
}
