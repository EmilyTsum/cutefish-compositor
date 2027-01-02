#ifdef CUTEFISH_FRAGMENT_HIGHP
precision highp float;
#else
precision mediump float;
#endif

uniform sampler2D uSource;
uniform vec2 uSrcSize;
uniform vec2 uDstSize;
uniform float uHasAlpha;
uniform int uSrcTf; // 0: sRGB, 1: Gamma22

vec3 decodeSource(vec3 c) {
    if (uSrcTf == 1)
        return pow(max(c, vec3(1e-7)), vec3(2.2)) * step(vec3(1e-7), c);
    vec3 low = c / 12.92;
    vec3 high = pow((c + 0.055) / 1.055, vec3(2.4));
    return mix(low, high, step(vec3(0.04045), c));
}

// Clamps pow() input away from zero so strict GLES drivers never emit NaN on
// the unused branch of mix().
vec3 encodeSource(vec3 c) {
    if (uSrcTf == 1)
        return pow(max(c, vec3(1e-7)), vec3(1.0 / 2.2)) * step(vec3(1e-7), c);
    vec3 low = c * 12.92;
    vec3 high = 1.055 * pow(max(c, vec3(1e-7)), vec3(1.0 / 2.4)) - 0.055;
    return mix(low, high, step(vec3(0.0031308), c));
}

// Fetches one texel from the previous mip level and converts it to
// premultiplied linear-light energy (a * decodeSource(rgb / a), a).
// Works identically for RGBA and BGR(A) byte orders because the transfer
// function is identical across R, G and B channels.
vec4 fetchLinear(vec2 coord) {
    vec2 uv = (coord + 0.5) / uSrcSize;
    vec4 s = texture2D(uSource, uv);
    if (uHasAlpha < 0.5) {
        return vec4(decodeSource(clamp(s.rgb, 0.0, 1.0)), 1.0);
    }
    if (s.a <= 1e-5) {
        return vec4(0.0);
    }
    vec3 straight = clamp(s.rgb / s.a, 0.0, 1.0);
    return vec4(decodeSource(straight) * s.a, s.a);
}

void main() {
    vec2 dst = floor(gl_FragCoord.xy);
    vec2 base = dst * 2.0;

    // Energy-conserving polyphase box weights:
    // - 1 tap when source dimension is 1
    // - 2 equal taps (0.5, 0.5) when source dimension is even
    // - 3 polyphase taps ((dstLen - i), dstLen, (i + 1)) / srcLen when odd > 1
    float oddX = step(0.5, uSrcSize.x - uDstSize.x * 2.0);
    float oddY = step(0.5, uSrcSize.y - uDstSize.y * 2.0);
    float singleX = step(uSrcSize.x, 1.5);
    float singleY = step(uSrcSize.y, 1.5);

    vec3 wx;
    if (singleX > 0.5) {
        wx = vec3(1.0, 0.0, 0.0);
    } else if (oddX > 0.5) {
        wx = vec3(uDstSize.x - dst.x, uDstSize.x, dst.x + 1.0) / uSrcSize.x;
    } else {
        wx = vec3(0.5, 0.5, 0.0);
    }

    vec3 wy;
    if (singleY > 0.5) {
        wy = vec3(1.0, 0.0, 0.0);
    } else if (oddY > 0.5) {
        wy = vec3(uDstSize.y - dst.y, uDstSize.y, dst.y + 1.0) / uSrcSize.y;
    } else {
        wy = vec3(0.5, 0.5, 0.0);
    }

    vec4 sum = vec4(0.0);
    sum += fetchLinear(base + vec2(0.0, 0.0)) * (wx.x * wy.x);
    if (wx.y > 0.0)
        sum += fetchLinear(base + vec2(1.0, 0.0)) * (wx.y * wy.x);
    if (wy.y > 0.0)
        sum += fetchLinear(base + vec2(0.0, 1.0)) * (wx.x * wy.y);
    if (wx.y > 0.0 && wy.y > 0.0)
        sum += fetchLinear(base + vec2(1.0, 1.0)) * (wx.y * wy.y);

    if (wx.z > 0.0) {
        sum += fetchLinear(base + vec2(2.0, 0.0)) * (wx.z * wy.x);
        if (wy.y > 0.0)
            sum += fetchLinear(base + vec2(2.0, 1.0)) * (wx.z * wy.y);
    }
    if (wy.z > 0.0) {
        sum += fetchLinear(base + vec2(0.0, 2.0)) * (wx.x * wy.z);
        if (wx.y > 0.0)
            sum += fetchLinear(base + vec2(1.0, 2.0)) * (wx.y * wy.z);
        if (wx.z > 0.0)
            sum += fetchLinear(base + vec2(2.0, 2.0)) * (wx.z * wy.z);
    }

    // Re-encode to the source's premultiplied encoding (a * encodeSource(lin), a).
    if (uHasAlpha < 0.5) {
        gl_FragColor = vec4(encodeSource(clamp(sum.rgb, 0.0, 1.0)), 1.0);
    } else if (sum.a <= 1e-5) {
        gl_FragColor = vec4(0.0);
    } else {
        vec3 straightLin = clamp(sum.rgb / sum.a, 0.0, 1.0);
        gl_FragColor = vec4(encodeSource(straightLin) * sum.a, sum.a);
    }
}
