#version 450

// A packed KSM1 mask: LSB0, row-major bit indices. The optional validity
// plane immediately follows the sky bit plane. This avoids CPU expansion.
layout(set = 0, binding = 0) uniform sampler2D skyPacked;
layout(set = 0, binding = 1) uniform sampler2D metricDepth;

layout(push_constant) uniform Params {
    vec4 opacityAndRange; // sky opacity, depth opacity, min Z, max Z (metres)
    ivec4 dims;           // sky width/height, depth width/height
    ivec4 flags;          // sky ready, depth ready, has validity, filter bits
} p;

layout(location = 0) in vec2 inUv;
layout(location = 0) out vec4 outColor;

uint maskBit(int bitIndex) {
    const int byteIndex = bitIndex >> 3;
    ivec2 texel = ivec2(byteIndex % 1024, byteIndex / 1024);
    uint packed = uint(round(texelFetch(skyPacked, texel, 0).r * 255.0));
    return (packed >> uint(bitIndex & 7)) & 1u;
}

// KSM1 is packed LSB0. Never linearly sample packed bytes: interpolate the
// decoded binary coverage instead. Invalid/unknown pixels contribute alpha 0.
float skyAt(ivec2 pixel) {
    pixel = clamp(pixel, ivec2(0), p.dims.xy - ivec2(1));
    int bitIndex = pixel.y * p.dims.x + pixel.x;
    int planeBytes = (p.dims.x * p.dims.y + 7) / 8;
    if (p.flags.z != 0 && maskBit(planeBytes * 8 + bitIndex) == 0u)
        return 0.0;
    return float(maskBit(bitIndex));
}

float sampleSky(vec2 uv) {
    if ((p.flags.w & 1) == 0) {
        return skyAt(ivec2(uv * vec2(p.dims.xy)));
    }
    vec2 texel = uv * vec2(p.dims.xy) - vec2(0.5);
    ivec2 base = ivec2(floor(texel));
    vec2 f = fract(texel);
    float a = mix(skyAt(base), skyAt(base + ivec2(1, 0)), f.x);
    float b = mix(skyAt(base + ivec2(0, 1)),
                  skyAt(base + ivec2(1, 1)), f.x);
    return mix(a, b, f.y);
}

float depthAt(ivec2 pixel) {
    pixel = clamp(pixel, ivec2(0), p.dims.zw - ivec2(1));
    float z = texelFetch(metricDepth, pixel, 0).r;
    return (isnan(z) || isinf(z) || z <= 0.0) ? 0.0 : z;
}

float sampleDepth(vec2 uv) {
    if ((p.flags.w & 2) == 0)
        return depthAt(ivec2(uv * vec2(p.dims.zw)));
    vec2 texel = uv * vec2(p.dims.zw) - vec2(0.5);
    ivec2 base = ivec2(floor(texel));
    vec2 f = fract(texel);
    float z00 = depthAt(base);
    float z10 = depthAt(base + ivec2(1, 0));
    float z01 = depthAt(base + ivec2(0, 1));
    float z11 = depthAt(base + ivec2(1, 1));
    vec4 w = vec4((1.0-f.x)*(1.0-f.y), f.x*(1.0-f.y),
                  (1.0-f.x)*f.y, f.x*f.y);
    // Do not blend invalid optical-Z (zero) into nearby valid metres.
    vec4 valid = vec4(z00>0.0, z10>0.0, z01>0.0, z11>0.0);
    vec4 vw = w * valid;
    float sum = dot(vw, vec4(1.0));
    if (sum <= 0.0) return 0.0;
    return dot(vw, vec4(z00, z10, z01, z11)) / sum;
}

// Packed near-to-far RGB anchors, shared with GtDepthPalette.hpp.
const uint depthPalettes[170] = uint[](
    0xfa4d29u, 0xf95e2au, 0xf96f2au, 0xf8802bu, 0xf8922cu, 0xf7a32cu, 0xf6b42du, 0xf6c52du, 0xf5d62eu, 0xdacb47u, 0xc0c060u, 0xa5b579u, 0x8aaa92u, 0x6f9eaau, 0x5593c3u, 0x3a88dcu, 0x1f7df5u,
    0x7a0403u, 0xa91601u, 0xd02f05u, 0xeb500eu, 0xfb7e21u, 0xfdac34u, 0xeecf3au, 0xcdec34u, 0xa4fc3cu, 0x6dfe62u, 0x32f298u, 0x18ddc2u, 0x28bcebu, 0x4294ffu, 0x466be3u, 0x4040a2u, 0x30123bu,
    0x9e0142u, 0xc1274au, 0xdd4a4cu, 0xf06744u, 0xf98e52u, 0xfdb567u, 0xfed481u, 0xfeec9fu, 0xffffbeu, 0xeff9a6u, 0xd6ee9bu, 0xb1dfa3u, 0x86cfa5u, 0x5eb9a9u, 0x3d95b8u, 0x4471b2u, 0x5e4fa2u,
    0xfcffa4u, 0xf2ea69u, 0xf9cb35u, 0xfcac11u, 0xf98e09u, 0xf1731du, 0xe45a31u, 0xd24644u, 0xbc3754u, 0xa32c61u, 0x8a226au, 0x71196eu, 0x57106eu, 0x3d0965u, 0x210c4au, 0x0b0724u, 0x000004u,
    0xfcfdbfu, 0xfde2a3u, 0xfec488u, 0xfea772u, 0xfc8961u, 0xf56b5cu, 0xe75263u, 0xd0416fu, 0xb73779u, 0x9c2e7fu, 0x832681u, 0x6a1c81u, 0x51127cu, 0x36106bu, 0x1d1147u, 0x0a0822u, 0x000004u,
    0xf0f921u, 0xf8df25u, 0xfdc527u, 0xfdac33u, 0xf89540u, 0xf0804eu, 0xe66c5cu, 0xda5a6au, 0xcc4778u, 0xbc3587u, 0xaa2395u, 0x9511a1u, 0x7e03a8u, 0x6600a7u, 0x4c02a1u, 0x310597u, 0x0d0887u,
    0xfde725u, 0xd8e219u, 0xaddc30u, 0x84d44bu, 0x5ec962u, 0x3fbc73u, 0x28ae80u, 0x1fa088u, 0x21918cu, 0x26828eu, 0x2c728eu, 0x33638du, 0x3b528bu, 0x424086u, 0x472d7bu, 0x48186au, 0x440154u,
    0xfee838u, 0xf0d846u, 0xdec958u, 0xcdbb63u, 0xbcae6cu, 0xaba072u, 0x9b9476u, 0x8c8878u, 0x7d7c78u, 0x6f7073u, 0x61656fu, 0x535a6du, 0x434e6cu, 0x32436du, 0x1a386fu, 0x002e6au, 0x00224eu,
    0xffffffu, 0xf0f0f0u, 0xe0e0e0u, 0xd0d0d0u, 0xc0c0c0u, 0xb0b0b0u, 0xa0a0a0u, 0x909090u, 0x808080u, 0x707070u, 0x606060u, 0x505050u, 0x404040u, 0x303030u, 0x202020u, 0x101010u, 0x000000u,
    0x800000u, 0xc40000u, 0xff1e00u, 0xff5900u, 0xff9400u, 0xffd000u, 0xe4ff13u, 0xb1ff46u, 0x7dff7au, 0x49ffadu, 0x16ffe1u, 0x00c0ffu, 0x0080ffu, 0x0040ffu, 0x0000ffu, 0x0000c8u, 0x000080u
);
vec3 unpackDepthRgb(uint rgb) {
    return vec3(float((rgb>>16u)&255u),float((rgb>>8u)&255u),float(rgb&255u))/255.0;
}
vec3 depthColor(float t) {
    int palette=clamp((p.flags.w >> 2) & 15,0,9);
    if ((p.flags.w & 64) != 0) t=1.0-t;
    float pos=clamp(t,0.0,1.0)*16.0;
    int lo=min(int(pos),15);
    int base=palette*17+lo;
    return mix(unpackDepthRgb(depthPalettes[base]),unpackDepthRgb(depthPalettes[base+1]),pos-float(lo));
}

void main() {
    float opacity = 0.0;
    vec3 color = vec3(0.0);

    if (p.flags.y != 0 && p.dims.z > 0 && p.dims.w > 0) {
        // Normalised RGB UV stretches the whole source map to the Raw
        // video viewport, e.g. KDM1 480x270 onto RGB 1920x1080.
        // KDM1 is optical-axis Z (not Euclidean object range_m).
        float z = sampleDepth(inUv);
        if (!isnan(z) && !isinf(z) && z > 0.0) {
            // Fixed logarithmic optical-Z scale: equal palette intervals
            // represent equal DISTANCE RATIOS, not equal metre deltas.
            // The legend shows near, geometric midpoint and far. The
            // range stays fixed across frames (no auto-normalisation).
            float nearZ = max(p.opacityAndRange.z, 0.01);
            float farZ = max(p.opacityAndRange.w, nearZ + 0.01);
            float t = clamp(log(max(z, nearZ) / nearZ) /
                            max(log(farZ / nearZ), 1e-6),
                            0.0, 1.0);
            if ((p.flags.w & 128) != 0) t=clamp((z-nearZ)/(farZ-nearZ),0.0,1.0);
            color = depthColor(t);
            opacity = p.opacityAndRange.y;
        }
    }

    if (p.flags.x != 0 && p.dims.x > 0 && p.dims.y > 0) {
        // Sky bitplane covers the entire RGB image; filter the decoded
        // coverage (not the packed texture bytes) at the chosen quality.
        float skyAlpha = p.opacityAndRange.x * sampleSky(inUv);
        if (skyAlpha > 0.0) {
            float combined = skyAlpha + opacity * (1.0 - skyAlpha);
            if (combined > 0.0)
                color = (vec3(0.15, 0.93, 0.97) * skyAlpha +
                         color * opacity * (1.0 - skyAlpha)) / combined;
            opacity = combined;
        }
    }
    outColor = vec4(color, opacity);
}
