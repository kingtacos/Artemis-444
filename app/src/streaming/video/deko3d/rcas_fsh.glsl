#version 460

layout (location = 0) in vec2 vTextureCoord;
layout (location = 0) out vec4 outColor;

layout (binding = 0) uniform sampler2D inputTexture;

layout (std140, binding = 0) uniform RcasConstants
{
    uvec4 control;
} u;

const float FSR_RCAS_LIMIT = 0.25 - (1.0 / 16.0);

float APrxMedRcpF1(float a)
{
    float b = uintBitsToFloat(0x7ef19fffu - floatBitsToUint(a));
    return b * (-b * a + 2.0);
}

float ARcpF1(float x)
{
    return 1.0 / x;
}

float ASatF1(float x)
{
    return clamp(x, 0.0, 1.0);
}

float AMax3F1(float x, float y, float z)
{
    return max(x, max(y, z));
}

float AMin3F1(float x, float y, float z)
{
    return min(x, min(y, z));
}

vec4 FsrRcasLoadF(ivec2 p, ivec2 maxCoord)
{
    return texelFetch(inputTexture, clamp(p, ivec2(0), maxCoord), 0);
}

void FsrRcasInputF(inout float r, inout float g, inout float b)
{
}

// Tight 3x3 edge-preserving perceptual bilateral deblock & mosquito-noise filter.
// Uses Rec.709 perceptual distance (avoids 3x neutral-gray vs single-channel bias)
// with a tight sigma (~5/255) to clean HEVC blocking without blurring fine texture.
float perceptualDist2(vec3 diff)
{
    const vec3 wLuma = vec3(0.2126, 0.7152, 0.0722);
    float dY = dot(diff, wLuma);
    vec3 dC = diff - vec3(dY);
    return dY * dY + 0.5 * dot(dC, dC);
}

vec3 applyDeblock3x3(ivec2 sp, ivec2 maxCoord, vec3 center, vec3 b, vec3 d, vec3 f, vec3 h,
                     float strength)
{
    vec3 a = FsrRcasLoadF(sp + ivec2(-1, -1), maxCoord).rgb;
    vec3 c = FsrRcasLoadF(sp + ivec2( 1, -1), maxCoord).rgb;
    vec3 g = FsrRcasLoadF(sp + ivec2(-1,  1), maxCoord).rgb;
    vec3 i = FsrRcasLoadF(sp + ivec2( 1,  1), maxCoord).rgb;

    const float invSigma2 = 1.0 / ((5.0 / 255.0) * (5.0 / 255.0));
    vec3 sum = center * 1.5;
    float wSum = 1.5;

    float w;
    w = 1.0 / (1.0 + perceptualDist2(b - center) * invSigma2); sum += b * w; wSum += w;
    w = 1.0 / (1.0 + perceptualDist2(d - center) * invSigma2); sum += d * w; wSum += w;
    w = 1.0 / (1.0 + perceptualDist2(f - center) * invSigma2); sum += f * w; wSum += w;
    w = 1.0 / (1.0 + perceptualDist2(h - center) * invSigma2); sum += h * w; wSum += w;

    w = 0.7 / (1.0 + perceptualDist2(a - center) * invSigma2); sum += a * w; wSum += w;
    w = 0.7 / (1.0 + perceptualDist2(c - center) * invSigma2); sum += c * w; wSum += w;
    w = 0.7 / (1.0 + perceptualDist2(g - center) * invSigma2); sum += g * w; wSum += w;
    w = 0.7 / (1.0 + perceptualDist2(i - center) * invSigma2); sum += i * w; wSum += w;

    return mix(center, sum / wSum, strength);
}

void FsrRcasF(out float pixR, out float pixG, out float pixB, uvec2 ip,
              ivec2 maxCoord, uvec4 con, float deblockStrength)
{
    ivec2 sp = ivec2(ip);
    vec3 b = FsrRcasLoadF(sp + ivec2(0, -1), maxCoord).rgb;
    vec3 d = FsrRcasLoadF(sp + ivec2(-1, 0), maxCoord).rgb;
    vec3 rawE = FsrRcasLoadF(sp, maxCoord).rgb;
    vec3 f = FsrRcasLoadF(sp + ivec2(1, 0), maxCoord).rgb;
    vec3 h = FsrRcasLoadF(sp + ivec2(0, 1), maxCoord).rgb;

    vec3 e = (deblockStrength > 0.0)
        ? applyDeblock3x3(sp, maxCoord, rawE, b, d, f, h, deblockStrength)
        : rawE;

    float bR = b.r;
    float bG = b.g;
    float bB = b.b;
    float dR = d.r;
    float dG = d.g;
    float dB = d.b;
    float eR = e.r;
    float eG = e.g;
    float eB = e.b;
    float fR = f.r;
    float fG = f.g;
    float fB = f.b;
    float hR = h.r;
    float hG = h.g;
    float hB = h.b;

    FsrRcasInputF(bR, bG, bB);
    FsrRcasInputF(dR, dG, dB);
    FsrRcasInputF(eR, eG, eB);
    FsrRcasInputF(fR, fG, fB);
    FsrRcasInputF(hR, hG, hB);

    float bL = bB * 0.5 + (bR * 0.5 + bG);
    float dL = dB * 0.5 + (dR * 0.5 + dG);
    // Compute RCAS noise suppression (nz) on raw pre-deblock center so
    // deblocking cannot fool RCAS into over-sharpening noisy regions.
    float eL = rawE.b * 0.5 + (rawE.r * 0.5 + rawE.g);
    float fL = fB * 0.5 + (fR * 0.5 + fG);
    float hL = hB * 0.5 + (hR * 0.5 + hG);

    float nz = 0.25 * bL + 0.25 * dL + 0.25 * fL + 0.25 * hL - eL;
    float lumaRange = max(
        AMax3F1(AMax3F1(bL, dL, eL), fL, hL) -
        AMin3F1(AMin3F1(bL, dL, eL), fL, hL), 1e-6);
    nz = ASatF1(abs(nz) * APrxMedRcpF1(lumaRange));
    nz = -0.5 * nz + 1.0;

    float mn4R = min(AMin3F1(bR, dR, fR), hR);
    float mn4G = min(AMin3F1(bG, dG, fG), hG);
    float mn4B = min(AMin3F1(bB, dB, fB), hB);
    float mx4R = max(AMax3F1(bR, dR, fR), hR);
    float mx4G = max(AMax3F1(bG, dG, fG), hG);
    float mx4B = max(AMax3F1(bB, dB, fB), hB);

    vec2 peakC = vec2(1.0, -4.0);
    // Guard against 0/0 NaN in pure black (mx4==0) or pure white (mn4==1) blocks.
    float hitMinR = min(mn4R, eR) * ARcpF1(max(4.0 * mx4R, 1e-6));
    float hitMinG = min(mn4G, eG) * ARcpF1(max(4.0 * mx4G, 1e-6));
    float hitMinB = min(mn4B, eB) * ARcpF1(max(4.0 * mx4B, 1e-6));
    float hitMaxR = (peakC.x - max(mx4R, eR)) * ARcpF1(min(4.0 * mn4R + peakC.y, -1e-6));
    float hitMaxG = (peakC.x - max(mx4G, eG)) * ARcpF1(min(4.0 * mn4G + peakC.y, -1e-6));
    float hitMaxB = (peakC.x - max(mx4B, eB)) * ARcpF1(min(4.0 * mn4B + peakC.y, -1e-6));
    float lobeR = max(-hitMinR, hitMaxR);
    float lobeG = max(-hitMinG, hitMaxG);
    float lobeB = max(-hitMinB, hitMaxB);
    float lobe = max(-FSR_RCAS_LIMIT,
                     min(AMax3F1(lobeR, lobeG, lobeB), 0.0)) *
                 uintBitsToFloat(con.x);

    lobe *= nz;

    float rcpL = APrxMedRcpF1(4.0 * lobe + 1.0);
    pixR = clamp((lobe * bR + lobe * dR + lobe * hR + lobe * fR + eR) * rcpL, 0.0, 1.0);
    pixG = clamp((lobe * bG + lobe * dG + lobe * hG + lobe * fG + eG) * rcpL, 0.0, 1.0);
    pixB = clamp((lobe * bB + lobe * dB + lobe * hB + lobe * fB + eB) * rcpL, 0.0, 1.0);
}

float interleavedGradientNoise(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

vec3 applyDeband(vec3 color, ivec2 ip, ivec2 size, float threshold, uint frame)
{
    vec2 seed = gl_FragCoord.xy + vec2(float(frame & 63u) * 5.588238);
    float r1 = interleavedGradientNoise(seed);
    float r2 = interleavedGradientNoise(seed + vec2(17.0, 31.0));
    // Tighter radius on 10-bit streams (threshold ~2/255) to protect fine detail.
    float radiusSpan = (threshold < 0.012) ? 7.0 : 13.0;
    float radius = 1.0 + r1 * radiusSpan;
    float angle = r2 * 1.5707963;
    vec2 dir = vec2(cos(angle), sin(angle)) * radius;
    vec2 invSize = 1.0 / vec2(size);
    vec2 uv = (vec2(ip) + 0.5) * invSize;
    vec2 d1 = dir * invSize;
    vec2 d2 = vec2(-dir.y, dir.x) * invSize;

    vec3 s0 = textureLod(inputTexture, uv + d1, 0.0).rgb;
    vec3 s1 = textureLod(inputTexture, uv - d1, 0.0).rgb;
    vec3 s2 = textureLod(inputTexture, uv + d2, 0.0).rgb;
    vec3 s3 = textureLod(inputTexture, uv - d2, 0.0).rgb;
    vec3 avg = 0.25 * (s0 + s1 + s2 + s3);

    vec3 diff = abs(color - avg);
    float maxDiff = max(diff.r, max(diff.g, diff.b));
    vec3 maxTap = max(max(abs(s0 - color), abs(s1 - color)),
                      max(abs(s2 - color), abs(s3 - color)));
    float maxTapDiff = max(maxTap.r, max(maxTap.g, maxTap.b));

    float w = smoothstep(threshold, threshold * 0.25, maxDiff) *
              smoothstep(threshold * 2.5, threshold * 0.75, maxTapDiff);
    return mix(color, avg, w);
}

vec3 applyDither(vec3 color, float strength, uint frame, bool staticSpatial)
{
    vec2 seed = staticSpatial
        ? gl_FragCoord.xy
        : (gl_FragCoord.xy + vec2(float(frame & 63u) * 5.588238));
    float n = interleavedGradientNoise(seed) - 0.5;
    // Mask exact 0.0 / 1.0 endpoints so pure black stays 0 and pure white stays 255.
    vec3 endMask = step(vec3(1e-5), color) * step(color, vec3(1.0 - 1e-5));
    return clamp(color + ((strength / 255.0) * n) * endMask, 0.0, 1.0);
}

void main()
{
    ivec2 size = textureSize(inputTexture, 0);
    ivec2 maxCoord = size - ivec2(1);
    ivec2 ip = clamp(ivec2(floor(vTextureCoord * vec2(size))),
                     ivec2(0), maxCoord);

    float ditherStrength = float(u.control.z & 0xFFFFu) * 0.001;
    float deblockStrength = float(u.control.z >> 16u) * 0.001;
    uint postFrame = u.control.w & 0x7FFFFFFFu;
    bool staticDither = (u.control.w & 0x80000000u) != 0u;

    vec3 color;
    if (u.control.x != 0u) {
        FsrRcasF(color.r, color.g, color.b, uvec2(ip), maxCoord, u.control, deblockStrength);
    } else {
        color = texelFetch(inputTexture, ip, 0).rgb;
        if (deblockStrength > 0.0) {
            vec3 b = FsrRcasLoadF(ip + ivec2(0, -1), maxCoord).rgb;
            vec3 d = FsrRcasLoadF(ip + ivec2(-1, 0), maxCoord).rgb;
            vec3 f = FsrRcasLoadF(ip + ivec2(1, 0), maxCoord).rgb;
            vec3 h = FsrRcasLoadF(ip + ivec2(0, 1), maxCoord).rgb;
            color = applyDeblock3x3(ip, maxCoord, color, b, d, f, h, deblockStrength);
        }
    }

    float debandThreshold = uintBitsToFloat(u.control.y);
    if (debandThreshold > 0.0) {
        color = applyDeband(color, ip, size, debandThreshold, postFrame);
    }

    if (ditherStrength > 0.0) {
        color = applyDither(color, ditherStrength, postFrame, staticDither);
    }

    outColor = vec4(color, 1.0);
}