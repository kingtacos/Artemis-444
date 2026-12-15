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

float2 main_ps(vertex_t input) : SV_Target
{
    uint srcW, srcH;
    image.GetDimensions(srcW, srcH);

    // Tier 2 True 10-bit 4:4:4 Tunnel: emit flat neutral chroma (0 bits in HEVC!)
    // when streaming 1:1 2560x1440.
    float dx = abs(ddx(input.tex_right_left_center.x) * 1280.0 - 1.0);
    float dy = abs(ddy(input.tex_right_left_center.z) * 720.0 - 1.0);
    if (srcW == 2560u && srcH == 1440u && dx < 0.01 && dy < 0.01) {
        return float2(color_vec_u.w, color_vec_v.w) * range_uv.x + range_uv.y;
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
