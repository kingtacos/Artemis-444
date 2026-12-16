#version 460

layout (location = 0) in vec2 vTextureCoord;
layout (location = 0) out vec4 outColor;

layout (binding = 0) uniform sampler2D plane0;
layout (binding = 1) uniform sampler2D plane1;
layout (binding = 2) uniform sampler2D planeH;

layout (std140, binding = 0) uniform Transformation
{
    mat3 yuvmat;
    vec4 offset;
    vec4 uv_data;
    vec4 orientation;
} u;

// BEGIN GENERATED LANCZOS3 (scripts/handheld_filter.py)
// Output centers alternate between phases 1/4 and 3/4. Reflect the
// second phase around the nearest integer texel. No per-pixel trig.
float sampleRow(vec2 center, float dx) {
    return (0.0187809473) * textureLod(plane0, center + vec2(dx * (-3.1170428178), 0.0), 0.0).r
         + (-0.0903305913) * textureLod(plane0, center + vec2(dx * (-2.0000000000), 0.0), 0.0).r
         + (0.7473721151) * textureLod(plane0, center + vec2(dx * (-0.1499916022), 0.0), 0.0).r
         + (0.4064876610) * textureLod(plane0, center + vec2(dx * (1.0000000000), 0.0), 0.0).r
         + (-0.0985696385) * textureLod(plane0, center + vec2(dx * (2.2882352941), 0.0), 0.0).r
         + (0.0162595064) * textureLod(plane0, center + vec2(dx * (4.0000000000), 0.0), 0.0).r;
}

float handheldY(vec2 uv) {
    const vec2 pixel = 1.0 / vec2(1920.0, 1080.0);
    vec2 p = uv * vec2(1920.0, 1080.0);
    vec2 center = (floor(p) + 0.5) * pixel;
    vec2 stepUV = sign(fract(p) - 0.5) * pixel;
    float y = (0.0187809473) * sampleRow(center + vec2(0.0, stepUV.y * (-3.1170428178)), stepUV.x)
            + (-0.0903305913) * sampleRow(center + vec2(0.0, stepUV.y * (-2.0000000000)), stepUV.x)
            + (0.7473721151) * sampleRow(center + vec2(0.0, stepUV.y * (-0.1499916022)), stepUV.x)
            + (0.4064876610) * sampleRow(center + vec2(0.0, stepUV.y * (1.0000000000)), stepUV.x)
            + (-0.0985696385) * sampleRow(center + vec2(0.0, stepUV.y * (2.2882352941)), stepUV.x)
            + (0.0162595064) * sampleRow(center + vec2(0.0, stepUV.y * (4.0000000000)), stepUV.x);
    // Bound ringing at high-contrast edges before RCAS. Leave two
    // luma codes of headroom to avoid flattening shallow gradients.
    float a = textureLod(plane0, center, 0.0).r;
    float b = textureLod(plane0, center + vec2(stepUV.x, 0.0), 0.0).r;
    float c = textureLod(plane0, center + vec2(0.0, stepUV.y), 0.0).r;
    float d = textureLod(plane0, center + stepUV, 0.0).r;
    return clamp(y, min(min(a,b),min(c,d)) - 2.0/255.0,
                    max(max(a,b),max(c,d)) + 2.0/255.0);
}
// END GENERATED LANCZOS3

// Separable 2-pass Lanczos-3 (mathematically identical to 2D handheldY, 2.1x fewer fetches):
// Pass 1 (orientation.y == 2.0): Horizontal 1D Lanczos-3, 1920x1080 -> 1280x1080 (R16F)
float handheldHorizontalY(vec2 uv) {
    const float pixelX = 1.0 / 1920.0;
    float px = uv.x * 1920.0;
    float centerX = (floor(px) + 0.5) * pixelX;
    float stepX = sign(fract(px) - 0.5) * pixelX;
    return sampleRow(vec2(centerX, uv.y), stepX);
}

// Pass 2 (orientation.y == 3.0): Vertical 1D Lanczos-3 on planeH + exact 2x2 ringing clamp
float handheldVerticalY(vec2 uv) {
    const vec2 pixel = 1.0 / vec2(1920.0, 1080.0);
    vec2 p = uv * vec2(1920.0, 1080.0);
    vec2 center = (floor(p) + 0.5) * pixel;
    vec2 stepUV = sign(fract(p) - 0.5) * pixel;
    float y = (0.0187809473) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (-3.1170428178)), 0.0).r
            + (-0.0903305913) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (-2.0000000000)), 0.0).r
            + (0.7473721151) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (-0.1499916022)), 0.0).r
            + (0.4064876610) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (1.0000000000)), 0.0).r
            + (-0.0985696385) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (2.2882352941)), 0.0).r
            + (0.0162595064) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (4.0000000000)), 0.0).r;
    vec4 g = textureGather(plane0, center + 0.5 * stepUV, 0);
    return clamp(y, min(min(g.x, g.y), min(g.z, g.w)) - 2.0/255.0,
                    max(max(g.x, g.y), max(g.z, g.w)) + 2.0/255.0);
}

// Separable 2-pass exact 2:1 Lanczos-3 (2560x1440 -> 1280x720):
// 12 symmetric taps merged into 6 hardware bilinear fetches (max error 1.1e-13).
// Output pixel center (k+0.5)/1280 == (2k+1.0)/2560 sits halfway between source
// texels 2k and 2k+1; chroma plane1 is 1280x720 (exact 1:1 native 4:4:4!).
// Pass 1 (orientation.y == 4.0): Horizontal 1D Lanczos-3, 2560x1440 -> 1280x1440 (R16F)
float handheldHorizontal2xY(vec2 uv) {
    const float px = 1.0 / 2560.0;
    return 0.5818906712 * (textureLod(plane0, uv + vec2(-0.7328706935 * px, 0.0), 0.0).r
                         + textureLod(plane0, uv + vec2(+0.7328706935 * px, 0.0), 0.0).r)
         - 0.1006359493 * (textureLod(plane0, uv + vec2(-2.8378378378 * px, 0.0), 0.0).r
                         + textureLod(plane0, uv + vec2(+2.8378378378 * px, 0.0), 0.0).r)
         + 0.0187452781 * (textureLod(plane0, uv + vec2(-4.6968034514 * px, 0.0), 0.0).r
                         + textureLod(plane0, uv + vec2(+4.6968034514 * px, 0.0), 0.0).r);
}

// Pass 2 (orientation.y == 5.0): Vertical 1D Lanczos-3 on planeH + exact 2x2 ringing clamp
float handheldVertical2xY(vec2 uv) {
    const float py = 1.0 / 1440.0;
    float y = 0.5818906712 * (textureLod(planeH, uv + vec2(0.0, -0.7328706935 * py), 0.0).r
                            + textureLod(planeH, uv + vec2(0.0, +0.7328706935 * py), 0.0).r)
            - 0.1006359493 * (textureLod(planeH, uv + vec2(0.0, -2.8378378378 * py), 0.0).r
                            + textureLod(planeH, uv + vec2(0.0, +2.8378378378 * py), 0.0).r)
            + 0.0187452781 * (textureLod(planeH, uv + vec2(0.0, -4.6968034514 * py), 0.0).r
                            + textureLod(planeH, uv + vec2(0.0, +4.6968034514 * py), 0.0).r);
    vec4 g = textureGather(plane0, uv, 0);
    return clamp(y, min(min(g.x, g.y), min(g.z, g.w)) - 2.0/255.0,
                    max(max(g.x, g.y), max(g.z, g.w)) + 2.0/255.0);
}

// Fast zero-SFU sRGB <-> Linear-Light transfer (Chilliant cubic, max error < 0.0005;
// avoids 12x MUFU pow() stalls on Tegra X1 while matching exact sRGB to >55 dB).
float srgbToLin(float c) {
    c = clamp(c, 0.0, 1.0);
    return c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878);
}

float linToSrgb(float c) {
    c = clamp(c, 0.0, 1.0);
    float s1 = sqrt(c);
    float s2 = sqrt(s1);
    float s3 = sqrt(s2);
    return clamp(0.585122381 * s1 + 0.783140355 * s2 - 0.368262736 * s3, 0.0, 1.0);
}

float rawYToLin(float rawY) {
    return srgbToLin((rawY - u.offset.x) * u.yuvmat[0][0]);
}

float linToRawY(float linY) {
    return linToSrgb(linY) / u.yuvmat[0][0] + u.offset.x;
}

// Separable 2-pass exact 2:1 Linear-Light Lanczos-3 (2560x1440 -> 1280x720):
// Pass 1 (orientation.y == 6.0): 12 L1-hit texelFetch taps converted to linear
// light before filtering into 1280x1440 R16F (signed half-float preserves
// negative Lanczos lobes cleanly without clipping).
float handheldHorizontal2xLinY(vec2 uv) {
    int bx = clamp(int(floor(uv.x * 1280.0)), 0, 1279) * 2;
    int oy = clamp(int(floor(uv.y * 1440.0)), 0, 1439);
    float s0 = rawYToLin(texelFetch(plane0, ivec2(bx,                    oy), 0).r)
             + rawYToLin(texelFetch(plane0, ivec2(min(bx + 1, 2559),     oy), 0).r);
    float s1 = rawYToLin(texelFetch(plane0, ivec2(max(bx - 1, 0),        oy), 0).r)
             + rawYToLin(texelFetch(plane0, ivec2(min(bx + 2, 2559),     oy), 0).r);
    float s2 = rawYToLin(texelFetch(plane0, ivec2(max(bx - 2, 0),        oy), 0).r)
             + rawYToLin(texelFetch(plane0, ivec2(min(bx + 3, 2559),     oy), 0).r);
    float s3 = rawYToLin(texelFetch(plane0, ivec2(max(bx - 3, 0),        oy), 0).r)
             + rawYToLin(texelFetch(plane0, ivec2(min(bx + 4, 2559),     oy), 0).r);
    float s4 = rawYToLin(texelFetch(plane0, ivec2(max(bx - 4, 0),        oy), 0).r)
             + rawYToLin(texelFetch(plane0, ivec2(min(bx + 5, 2559),     oy), 0).r);
    float s5 = rawYToLin(texelFetch(plane0, ivec2(max(bx - 5, 0),        oy), 0).r)
             + rawYToLin(texelFetch(plane0, ivec2(min(bx + 6, 2559),     oy), 0).r);
    return  0.4463853870 * s0
          + 0.1355052841 * s1
          - 0.0666373178 * s2
          - 0.0339986315 * s3
          + 0.0150561427 * s4
          + 0.0036891354 * s5;
}

// Pass 2 (orientation.y == 7.0): Vertical 1D Lanczos-3 on linear R16F planeH
// (bilinear merges are exact in linear space!) -> sRGB raw luma, no tight 2x2 clamp.
float handheldVertical2xLinY(vec2 uv) {
    const float py = 1.0 / 1440.0;
    float lin = 0.5818906712 * (textureLod(planeH, uv + vec2(0.0, -0.7328706935 * py), 0.0).r
                              + textureLod(planeH, uv + vec2(0.0, +0.7328706935 * py), 0.0).r)
              - 0.1006359493 * (textureLod(planeH, uv + vec2(0.0, -2.8378378378 * py), 0.0).r
                              + textureLod(planeH, uv + vec2(0.0, +2.8378378378 * py), 0.0).r)
              + 0.0187452781 * (textureLod(planeH, uv + vec2(0.0, -4.6968034514 * py), 0.0).r
                              + textureLod(planeH, uv + vec2(0.0, +4.6968034514 * py), 0.0).r);
    return linToRawY(lin);
}

// Separable 2-pass exact 3:2 Linear-Light Lanczos-3 (1920x1080 -> 1280x720):
// Pass 1 (orientation.y == 8.0): 9 integer taps converted to linear light.
float handheldHorizontal1080LinY(vec2 uv) {
    float px = uv.x * 1920.0;
    int cx = int(floor(px));
    int sx = (fract(px) >= 0.5) ? 1 : -1;
    int oy = clamp(int(floor(uv.y * 1080.0)), 0, 1079);
    return  0.0021981750 * rawYToLin(texelFetch(plane0, ivec2(clamp(cx - 4 * sx, 0, 1919), oy), 0).r)
          + 0.0165827723 * rawYToLin(texelFetch(plane0, ivec2(clamp(cx - 3 * sx, 0, 1919), oy), 0).r)
          - 0.0903305913 * rawYToLin(texelFetch(plane0, ivec2(clamp(cx - 2 * sx, 0, 1919), oy), 0).r)
          + 0.1120995410 * rawYToLin(texelFetch(plane0, ivec2(clamp(cx - 1 * sx, 0, 1919), oy), 0).r)
          + 0.6352725741 * rawYToLin(texelFetch(plane0, ivec2(clamp(cx,          0, 1919), oy), 0).r)
          + 0.4064876610 * rawYToLin(texelFetch(plane0, ivec2(clamp(cx + 1 * sx, 0, 1919), oy), 0).r)
          - 0.0701583898 * rawYToLin(texelFetch(plane0, ivec2(clamp(cx + 2 * sx, 0, 1919), oy), 0).r)
          - 0.0284112488 * rawYToLin(texelFetch(plane0, ivec2(clamp(cx + 3 * sx, 0, 1919), oy), 0).r)
          + 0.0162595064 * rawYToLin(texelFetch(plane0, ivec2(clamp(cx + 4 * sx, 0, 1919), oy), 0).r);
}

// Pass 2 (orientation.y == 9.0): Vertical 1D Lanczos-3 on linear R16F planeH.
float handheldVertical1080LinY(vec2 uv) {
    const vec2 pixel = 1.0 / vec2(1920.0, 1080.0);
    vec2 p = uv * vec2(1920.0, 1080.0);
    vec2 center = (floor(p) + 0.5) * pixel;
    vec2 stepUV = sign(fract(p) - 0.5) * pixel;
    float lin = (0.0187809473) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (-3.1170428178)), 0.0).r
              + (-0.0903305913) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (-2.0000000000)), 0.0).r
              + (0.7473721151) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (-0.1499916022)), 0.0).r
              + (0.4064876610) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (1.0000000000)), 0.0).r
              + (-0.0985696385) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (2.2882352941)), 0.0).r
              + (0.0162595064) * textureLod(planeH, vec2(uv.x, center.y + stepUV.y * (4.0000000000)), 0.0).r;
    return linToRawY(lin);
}

// Joint-bilateral 4-tap luma-guided chroma upsampling (4:2:0 -> 4:4:4).
// Uses hardware textureGather (TLD4) for chroma and L2-hot planeH on the
// separable 1080p path to avoid cold plane0 DRAM reads.
vec2 sampleChromaGuided(vec2 uv, float luma, bool usePlaneH, bool planeHLinear) {
    vec2 cSize = usePlaneH ? vec2(960.0, 540.0) : vec2(textureSize(plane1, 0));
    vec2 invC = 1.0 / cSize;
    // Compensate MPEG-2 / HEVC Type-0 (Left) horizontal chroma siting:
    // chroma sample i sits at luma pixel 2*i (left-aligned) rather than 2*i+0.5.
    vec2 cUv = vec2(uv.x + 0.25 * invC.x, uv.y);
    vec2 f = cUv * cSize - 0.5;
    vec2 base = floor(f);
    vec2 frac = clamp(f - base, 0.0, 1.0);

    vec2 uv00 = (base + 0.5) * invC;
    vec2 uv10 = uv00 + vec2(invC.x, 0.0);
    vec2 uv01 = uv00 + vec2(0.0, invC.y);
    vec2 uv11 = uv00 + invC;

    // GLSL textureGather order: x=(0,1), y=(1,1), z=(1,0), w=(0,0).
    vec4 uG = textureGather(plane1, cUv, 0);
    vec4 vG = textureGather(plane1, cUv, 1);

    float d00, d10, d01, d11;
    if (usePlaneH) {
        float y00 = textureLod(planeH, uv00, 0.0).r;
        float y10 = textureLod(planeH, uv10, 0.0).r;
        float y01 = textureLod(planeH, uv01, 0.0).r;
        float y11 = textureLod(planeH, uv11, 0.0).r;
        if (planeHLinear) {
            y00 = linToRawY(y00);
            y10 = linToRawY(y10);
            y01 = linToRawY(y01);
            y11 = linToRawY(y11);
        }
        d00 = y00 - luma;
        d10 = y10 - luma;
        d01 = y01 - luma;
        d11 = y11 - luma;
    } else {
        d00 = textureLod(plane0, uv00, 0.0).r - luma;
        d10 = textureLod(plane0, uv10, 0.0).r - luma;
        d01 = textureLod(plane0, uv01, 0.0).r - luma;
        d11 = textureLod(plane0, uv11, 0.0).r - luma;
    }

    const float kEdge = 180.0;
    vec4 d = vec4(d01, d11, d10, d00);
    vec4 bW = vec4((1.0 - frac.x) * frac.y,
                   frac.x * frac.y,
                   frac.x * (1.0 - frac.y),
                   (1.0 - frac.x) * (1.0 - frac.y));
    vec4 w = bW / (1.0 + d * d * kEdge);
    float invSum = 1.0 / max(dot(w, vec4(1.0)), 1e-6);
    return vec2(dot(uG, w), dot(vG, w)) * invSum;
}

// Fast ST.2084 PQ + BT.2020 -> sRGB SDR tone mapper if host emits HDR10 PQ.
vec3 pqToSdr(vec3 pq) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;

    vec3 p = pow(clamp(pq, 0.0, 1.0), vec3(1.0 / m2));
    vec3 lin = pow(max(p - c1, 0.0) / max(c2 - c3 * p, 1e-6), vec3(1.0 / m1));
    // Normalize 203 nits SDR reference white -> 1.0.
    lin *= (10000.0 / 203.0);

    // BT.2020 linear -> BT.709 linear
    const mat3 bt2020To709 = mat3(
         1.6605, -0.1246, -0.0182,
        -0.5876,  1.1329, -0.1006,
        -0.0728, -0.0083,  1.1187
    );
    lin = max(bt2020To709 * lin, 0.0);

    // Filmic ACES-like curve
    vec3 mapped = (lin * (2.51 * lin + 0.03)) /
                  (lin * (2.43 * lin + 0.59) + 0.14);
    mapped = clamp(mapped, 0.0, 1.0);

    // Linear -> sRGB
    vec3 lo = 12.92 * mapped;
    vec3 hi = 1.055 * pow(mapped, vec3(1.0 / 2.4)) - 0.055;
    return mix(lo, hi, step(vec3(0.0031308), mapped));
}

// Branchless 4x folded triangle-wave inverse (base Y + BR Tri(4*Y))
float triInv4(float base, float tri) {
    tri = clamp(tri, 0.0, 1.0);
    float c0 = tri * 0.25;
    float c1 = (2.0 - tri) * 0.25;
    float c2 = (2.0 + tri) * 0.25;
    float c3 = (4.0 - tri) * 0.25;
    float d0 = abs(c0 - base);
    float d1 = abs(c1 - base);
    float d2 = abs(c2 - base);
    float d3 = abs(c3 - base);
    float w1 = step(d1, d0);
    float best = mix(c0, c1, w1);
    float bd = mix(d0, d1, w1);
    float w2 = step(d2, bd);
    best = mix(best, c2, w2);
    bd = mix(bd, d2, w2);
    best = mix(best, c3, step(d3, bd));
    float distFold = min(tri, 1.0 - tri);
    float w = 16.0 * clamp(distFold * 25.0, 0.0, 1.0);
    return clamp((base + w * best) / (1.0 + w), 0.0, 1.0);
}

// Branchless sparse dead-zoned polyphase branch hint -> segment center estimate for Tri(3*C)
float sparseHint3ToEst(float h) {
    float s0 = 0.16666667 + h * (0.16666667 / 0.32);
    float s1 = 0.33333333 + (h - 0.32) * (0.33333333 / 0.36);
    float s2 = 0.66666667 + (h - 0.68) * (0.16666667 / 0.32);
    return mix(mix(s0, s1, step(0.32, h)), s2, step(0.68, h));
}

// Branchless 3x folded triangle-wave inverse (pure VIP-Y precision, zero chroma-QP noise)
float triInv3Pure(float hintEst, float tri) {
    tri = clamp(tri, 0.0, 1.0);
    float c0 = tri * (1.0 / 3.0);
    float c1 = (2.0 - tri) * (1.0 / 3.0);
    float c2 = (2.0 + tri) * (1.0 / 3.0);
    float d0 = abs(c0 - hintEst);
    float d1 = abs(c1 - hintEst);
    float d2 = abs(c2 - hintEst);
    float w1 = step(d1, d0);
    float best = mix(c0, c1, w1);
    float bd = mix(d0, d1, w1);
    best = mix(best, c2, step(d2, bd));
    return clamp(best, 0.0, 1.0);
}

void main()
{
    // uv_data = (cropOriginXY / frameSize, frameSize / cropSize).
    // Map the destination quad across the cropped rect in logical UV space,
    // then rotate into the real NV12 texture when orientation != 0.
    // (vTC - origin) * scale is wrong for Fill/zoom crops and blows up under
    // 90/270 rotation when logical aspect no longer matches the screen.
    vec2 uv = u.uv_data.xy + vTextureCoord / u.uv_data.zw;
    if (u.orientation.x == 90.0)
        uv = vec2(uv.y, 1.0 - uv.x);
    else if (u.orientation.x == 180.0)
        uv = vec2(1.0 - uv.x, 1.0 - uv.y);
    else if (u.orientation.x == 270.0)
        uv = vec2(1.0 - uv.y, uv.x);

    if (u.orientation.y > 1.5 && u.orientation.y < 2.5) {
        outColor = vec4(handheldHorizontalY(uv), 0.0, 0.0, 1.0);
        return;
    }
    if (u.orientation.y > 3.5 && u.orientation.y < 4.5) {
        outColor = vec4(handheldHorizontal2xY(uv), 0.0, 0.0, 1.0);
        return;
    }
    if (u.orientation.y > 5.5 && u.orientation.y < 6.5) {
        outColor = vec4(handheldHorizontal2xLinY(uv), 0.0, 0.0, 1.0);
        return;
    }
    if (u.orientation.y > 7.5 && u.orientation.y < 8.5) {
        outColor = vec4(handheldHorizontal1080LinY(uv), 0.0, 0.0, 1.0);
        return;
    }

    // Mode 10.0: Single-pass True 10-bit 4:4:4 6-Plane Sparse-DZ Polyphase Folded BT.709 YCbCr unpacker.
    //   TL (0..1279,   0..719)  = SqrtRGB Y
    //   TR (1280..2559,0..719)  = Tri(3 * Cb01)
    //   BL (0..1279, 720..1439) = Tri(3 * Cr01)
    //   BR (1280..2559,720..1439)= Tri(4 * Y) (except 32x32 auto-detect X marker at bottom-right)
    //   plane1 (1280x720 UV)    = Motion-aligned polyphase Sparse-DZ branch hints for Cb & Cr
    if (u.orientation.y > 9.5) {
        float scaleY = u.yuvmat[0][0];
        float offY = u.offset.x;
        float scaleUV = (offY > 0.01) ? (scaleY * (219.0 / 224.0)) : scaleY;

        ivec2 p = clamp(ivec2(uv * vec2(1280.0, 720.0)), ivec2(0), ivec2(1279, 719));
        float yRaw     = texelFetch(plane0, p, 0).r;
        float cbTriRaw = texelFetch(plane0, ivec2(p.x + 1280, p.y), 0).r;
        float crTriRaw = texelFetch(plane0, ivec2(p.x, p.y + 720), 0).r;
        float yTriRaw  = texelFetch(plane0, ivec2(p.x + 1280, p.y + 720), 0).r;

        // Polyphase motion-aligned plane1 coordinate using pure float/textureLod (no integer multiply)
        vec2 fp        = vec2(p);
        vec2 halfP     = floor(fp * 0.5);
        vec2 oddP      = fp - halfP * 2.0;
        vec2 uvCoord   = (halfP + oddP * vec2(640.0, 360.0) + 0.5) * vec2(1.0 / 1280.0, 1.0 / 720.0);
        vec2 uvRaw     = textureLod(plane1, uvCoord, 0.0).rg;

        vec4 yP = clamp((vec4(yRaw, cbTriRaw, crTriRaw, yTriRaw) - offY) * scaleY, 0.0, 1.0);
        vec2 uvH = clamp((uvRaw - u.offset.yz) * scaleUV + 0.5, 0.0, 1.0);

        // Preserve seamless fallback inside the 32x32 bottom-right auto-detect X marker,
        // unpack BT.709 YCbCr in SqrtRGB(e=0.01) space, then invert RGB = (rgbW * span + 0.1)^2 - 0.01.
        float isMarker = step(1247.5, fp.x) * step(687.5, fp.y);
        float yVal = mix(triInv4(yP.x, yP.w), yP.x, isMarker);
        float cb01 = triInv3Pure(sparseHint3ToEst(uvH.x), yP.y);
        float cr01 = triInv3Pure(sparseHint3ToEst(uvH.y), yP.z);
        float cb   = cb01 - 0.5;
        float cr   = cr01 - 0.5;
        vec3 rgbW  = clamp(vec3(
            yVal + 1.5748 * cr,
            yVal - 0.18732427 * cb - 0.46812427 * cr,
            yVal + 1.8556 * cb
        ), 0.0, 1.0);
        vec3 rgbT  = rgbW * 0.90498756 + 0.1;
        vec3 rgb   = clamp(rgbT * rgbT - 0.01, 0.0, 1.0);
        if (u.offset.w > 0.0) {
            // Frame-animated zero-mean TPDF (triangular PDF) 10-bit -> 8-bit dither.
            // offset.w >= 1.0 carries 1 + (frameIdx & 63) for temporal animation at 1/255 amp.
            float isAnim = step(0.5, u.offset.w);
            float amp = mix(u.offset.w, 1.0 / 255.0, isAnim);
            float fidx = u.offset.w * isAnim;
            vec2 pD = gl_FragCoord.xy + 5.588238 * fidx;
            float r1 = fract(52.9829189 * fract(dot(pD, vec2(0.06711056, 0.00583715))));
            float r2 = fract(52.9829189 * fract(dot(pD + vec2(17.0, 31.0), vec2(0.06711056, 0.00583715))));
            float n = r1 - r2;
            vec3 endMask = step(vec3(1e-5), rgb) * step(rgb, vec3(1.0 - 1e-5));
            rgb = clamp(rgb + (amp * n) * endMask, 0.0, 1.0);
        }
        outColor = vec4(rgb, 1.0);
        return;
    }

    float luma;
    vec2 chroma;
    if (u.orientation.y > 8.5) {
        // 1080p Linear-Light Pass 2 (9.0)
        luma = handheldVertical1080LinY(uv);
        chroma = u.orientation.z > 0.5
            ? sampleChromaGuided(uv, luma, true, true)
            : texture(plane1, uv).rg;
    } else if (u.orientation.y > 6.5) {
        // 1440p Linear-Light Pass 2 (7.0) + 4-tap Catmull-Rom Type-0 horizontal chroma shift (t = +0.25)
        luma = handheldVertical2xLinY(uv);
        ivec2 ci = clamp(ivec2(uv * vec2(1280.0, 720.0)), ivec2(0), ivec2(1279, 719));
        vec2 cm1 = texelFetch(plane1, ivec2(max(ci.x - 1, 0),    ci.y), 0).rg;
        vec2 c0  = texelFetch(plane1, ci, 0).rg;
        vec2 c1  = texelFetch(plane1, ivec2(min(ci.x + 1, 1279), ci.y), 0).rg;
        vec2 c2  = texelFetch(plane1, ivec2(min(ci.x + 2, 1279), ci.y), 0).rg;
        vec2 cr  = -0.0703125 * cm1 + 0.8671875 * c0 + 0.2265625 * c1 - 0.0234375 * c2;
        chroma   = clamp(cr, min(c0, c1), max(c0, c1));
    } else if (u.orientation.y > 4.5) {
        // Legacy 1440p Gamma-Clamped Pass 2 (5.0) + 2-tap Type-0 chroma (kept for live A/B comparison)
        luma = handheldVertical2xY(uv);
        ivec2 ci = clamp(ivec2(uv * vec2(1280.0, 720.0)), ivec2(0), ivec2(1279, 719));
        vec2 c0 = texelFetch(plane1, ci, 0).rg;
        vec2 c1 = texelFetch(plane1, ivec2(min(ci.x + 1, 1279), ci.y), 0).rg;
        chroma = mix(c0, c1, 0.25);
    } else {
        bool sep1080 = u.orientation.y > 2.5;
        luma = sep1080
            ? handheldVerticalY(uv)
            : (u.orientation.y > 0.5 ? handheldY(uv) : textureLod(plane0, uv, 0.0).r);
        chroma = u.orientation.z > 0.5
            ? sampleChromaGuided(uv, luma, sep1080, false)
            : texture(plane1, uv).rg;
    }
    vec3 yuv = vec3(luma, chroma) - u.offset.xyz;
    vec3 rgb = clamp(u.yuvmat * yuv, 0.0, 1.0);
    if (u.orientation.w > 0.5)
        rgb = pqToSdr(rgb);
    // Inline 10-bit->8-bit spatial IGN dither when rendering direct to swapchain.
    // Mask exact 0.0 / 1.0 endpoints so pure black stays 0 and pure white stays 255.
    if (u.offset.w > 0.0) {
        float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
        vec3 endMask = step(vec3(1e-5), rgb) * step(rgb, vec3(1.0 - 1e-5));
        rgb = clamp(rgb + (u.offset.w * n) * endMask, 0.0, 1.0);
    }

    outColor = vec4(rgb, 1.0);
}
