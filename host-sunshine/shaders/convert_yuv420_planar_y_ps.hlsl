#include "include/convert_base.hlsl"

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

static const float kL3[12] = {
     0.0036891354,  0.0150561427, -0.0339986315, -0.0666373178,
     0.1355052841,  0.4463853870,  0.4463853870,  0.1355052841,
    -0.0666373178, -0.0339986315,  0.0150561427,  0.0036891354
};

// Exact IEC 61966-2-1 piecewise sRGB <-> Linear-Light transfer (preserves deep-shadow accuracy < 0.05)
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

float triFwd(float x, float n) {
    float t = saturate(x) * n;
    float k = floor(t);
    float frac = t - k;
    return saturate((fmod(k, 2.0) > 0.5) ? (1.0 - frac) : frac);
}

// Shadow-warped RGB: rgbS = (sqrt(RGB + 0.01) - 0.1) / (sqrt(1.01) - 0.1)
// Boosts dark luma (5.5x base, 22x folded) AND dark red/green/fog chroma (up to 16.5x folded)
// simultaneously before BT.709 YCbCr, with zero clipping across the full sRGB cube.
float3 sqrtRgbFwd(float3 c) {
    return saturate((sqrt(saturate(c) + 0.01) - 0.1) * 1.10498756);
}

float main_ps(vertex_t input) : SV_Target
{
    uint srcW, srcH;
    image.GetDimensions(srcW, srcH);

    // True 10-bit 4:4:4 6-Plane Sparse-DZ Polyphase Folded BT.709 YCbCr (Tri4Y / Tri3C):
    //   TL (0..1279,   0..719)  = 32-bit Linear-Light Lanczos-3 SqrtRGB Y = 0.2126*R + 0.7152*G + 0.0722*B
    //   TR (1280..2559,0..719)  = Tri(3 * Cb01), Cb01 = (B - Y) / 1.8556 + 0.5
    //   BL (0..1279, 720..1439) = Tri(3 * Cr01), Cr01 = (R - Y) / 1.5748 + 0.5
    //   BR (1280..2559,720..1439)= Tri(4 * Y) + 32x32 auto-detect X marker at bottom-right
    //   (Paired with convert_yuv420_packed_uv_type0_ps.hlsl Sparse-DZ Polyphase Cb/Cr branch hints)
    float dx = abs(ddx(input.tex_coord.x) * 2560.0 - 1.0);
    float dy = abs(ddy(input.tex_coord.y) * 1440.0 - 1.0);
    if (srcW == 2560u && srcH == 1440u && dx < 0.01 && dy < 0.01) {
        int2 p = int2(input.viewpoint_pos.xy);
        float v = 0.0;
        if (p.x >= 2528 && p.y >= 1408) {
            bool rx = (p.x >= 2544);
            bool ry = (p.y >= 1424);
            v = (rx == ry) ? 1.0 : 0.0;
        } else {
            int qx = (p.x >= 1280) ? (p.x - 1280) : p.x;
            int qy = (p.y >= 720)  ? (p.y - 720)  : p.y;
            int bx = qx * 2;
            int by = qy * 2;

            float3 acc = float3(0.0, 0.0, 0.0);
            [loop]
            for (int ty = 0; ty < 12; ++ty) {
                int sy = clamp(by + ty - 5, 0, 1439);
                float3 rowAcc = float3(0.0, 0.0, 0.0);
                [loop]
                for (int tx = 0; tx < 12; ++tx) {
                    int sx = clamp(bx + tx - 5, 0, 2559);
                    float3 pix = image.Load(int3(sx, sy, 0)).rgb;
                    rowAcc += srgbToLin3(pix) * kL3[tx];
                }
                acc += rowAcc * kL3[ty];
            }
            float3 rgb = sqrtRgbFwd(linToSrgb3(acc));
            float yVal = saturate(0.2126 * rgb.r + 0.7152 * rgb.g + 0.0722 * rgb.b);
            if (p.x >= 1280 && p.y >= 720) {
                v = triFwd(yVal, 4.0);
            } else if (p.x >= 1280) {
                float cb01 = saturate((rgb.b - yVal) * (1.0 / 1.8556) + 0.5);
                v = triFwd(cb01, 3.0);
            } else if (p.y >= 720) {
                float cr01 = saturate((rgb.r - yVal) * (1.0 / 1.5748) + 0.5);
                v = triFwd(cr01, 3.0);
            } else {
                v = yVal;
            }
        }
        float y = dot(color_vec_y.xyz, float3(v, v, v)) + color_vec_y.w;
        // Round to exact nearest 10-bit/8-bit code before P010 scaling to eliminate >>6 truncation bias
        if (range_y.x < 0.5) y = round(y);
        return y * range_y.x + range_y.y;
    }

    // Stock fallback for all non-1440p or scaled streams
    float3 rgb = CONVERT_FUNCTION(image.Sample(def_sampler, input.tex_coord, 0).rgb);
    float y = dot(color_vec_y.xyz, rgb) + color_vec_y.w;
    return y * range_y.x + range_y.y;
}
