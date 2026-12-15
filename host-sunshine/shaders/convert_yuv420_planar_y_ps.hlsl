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

float srgbToLin1(float c) {
    c = saturate(c);
    return (c <= 0.04045) ? (c * (1.0 / 12.92)) : pow((c + 0.055) * (1.0 / 1.055), 2.4);
}

float linToSrgb1(float c) {
    c = saturate(c);
    return (c <= 0.0031308) ? (12.92 * c) : (1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

float main_ps(vertex_t input) : SV_Target
{
    uint srcW, srcH;
    image.GetDimensions(srcW, srcH);

    // Tier 2 True 10-bit 4:4:4 Linear-Light RGB Tunnel (active ONLY on 1:1 2560x1440):
    //   TL (0..1279,   0..719)  = 32-bit Linear-Light Lanczos-3 Green
    //   TR (1280..2559,0..719)  = 32-bit Linear-Light Lanczos-3 Red
    //   BL (0..1279, 720..1439) = 32-bit Linear-Light Lanczos-3 Blue
    //   BR (1280..2559,720..1439)= Black (0) + 32x32 auto-detect X marker at bottom-right
    float dx = abs(ddx(input.tex_coord.x) * 2560.0 - 1.0);
    float dy = abs(ddy(input.tex_coord.y) * 1440.0 - 1.0);
    if (srcW == 2560u && srcH == 1440u && dx < 0.01 && dy < 0.01) {
        int2 p = int2(input.viewpoint_pos.xy);
        float v = 0.0;
        if (p.x >= 1280 && p.y >= 720) {
            if (p.x >= 2528 && p.y >= 1408) {
                bool rx = (p.x >= 2544);
                bool ry = (p.y >= 1424);
                v = (rx == ry) ? 1.0 : 0.0;
            }
        } else {
            int qx = (p.x >= 1280) ? (p.x - 1280) : p.x;
            int qy = (p.y >= 720)  ? (p.y - 720)  : p.y;
            int bx = qx * 2;
            int by = qy * 2;
            int chan = (p.x >= 1280) ? 0 : ((p.y >= 720) ? 2 : 1); // TR=R(0), TL=G(1), BL=B(2)

            float acc = 0.0;
            [loop]
            for (int ty = 0; ty < 12; ++ty) {
                int sy = clamp(by + ty - 5, 0, 1439);
                float rowAcc = 0.0;
                [loop]
                for (int tx = 0; tx < 12; ++tx) {
                    int sx = clamp(bx + tx - 5, 0, 2559);
                    float3 pix = image.Load(int3(sx, sy, 0)).rgb;
                    float ch = (chan == 0) ? pix.r : ((chan == 1) ? pix.g : pix.b);
                    rowAcc += srgbToLin1(ch) * kL3[tx];
                }
                acc += rowAcc * kL3[ty];
            }
            v = linToSrgb1(acc);
        }
        float y = dot(color_vec_y.xyz, float3(v, v, v)) + color_vec_y.w;
        return y * range_y.x + range_y.y;
    }

    // Stock fallback for all non-1440p or scaled streams
    float3 rgb = CONVERT_FUNCTION(image.Sample(def_sampler, input.tex_coord, 0).rgb);
    float y = dot(color_vec_y.xyz, rgb) + color_vec_y.w;
    return y * range_y.x + range_y.y;
}
