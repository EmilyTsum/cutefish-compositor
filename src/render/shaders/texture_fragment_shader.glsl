varying vec2 vTexCoord;
uniform sampler2D uTexture;
uniform float uAlpha;
uniform float uSwizzle;
uniform float uHasAlpha;
uniform float uColorConvert;
uniform mat3 uColorMatrix;
uniform int uSrcTf;
uniform float uSrcPower;
uniform int uDstTf;
uniform float uDstPower;
uniform float uSrcReference;
uniform float uSrcMaxLuminance;
uniform float uDstReference;
uniform float uDstMaxLuminance;

vec3 srgbToLinear(vec3 c) {
    vec3 low = c / 12.92;
    vec3 high = pow((c + 0.055) / 1.055, vec3(2.4));
    return mix(high, low, step(c, vec3(0.04045)));
}

vec3 linearToSrgb(vec3 c) {
    vec3 low = c * 12.92;
    vec3 high = 1.055 * pow(max(c, vec3(0.0031308)), vec3(1.0 / 2.4)) - 0.055;
    return mix(high, low, step(c, vec3(0.0031308)));
}

vec3 safePow(vec3 c, float p) {
    return pow(max(c, vec3(1e-7)), vec3(p)) * step(vec3(1e-7), c);
}

vec3 sanitizeFinite(vec3 c) {
    return vec3(
        (c.r >= -1e30 && c.r <= 1e30) ? c.r : 0.0,
        (c.g >= -1e30 && c.g <= 1e30) ? c.g : 0.0,
        (c.b >= -1e30 && c.b <= 1e30) ? c.b : 0.0
    );
}

vec3 applyEotf(vec3 c, int tf, float power) {
    c = sanitizeFinite(c);
    if (tf == 2)
        return c;
    if (tf == 3)
        return sign(c) * safePow(abs(c), max(power, 1e-4));
    c = max(c, vec3(0.0));
    if (tf == 0)
        return srgbToLinear(c);
    if (tf == 1)
        return safePow(c, 2.2);
    if (tf == 4) {
        vec3 p = pow(c, vec3(1.0 / 78.84375));
        vec3 n = max(p - vec3(0.8359375), vec3(0.0));
        vec3 d = vec3(18.8515625) - vec3(18.6875) * p;
        return pow(n / d, vec3(1.0 / 0.1593017578)) * (10000.0 / max(uSrcReference, 0.001));
    }
    if (tf == 5) {
        vec3 low = c * c / 3.0;
        vec3 high = (exp((c - vec3(0.5599107)) / vec3(0.17883277)) + vec3(0.28466892)) / 12.0;
        vec3 scene = mix(high, low, step(c, vec3(0.5)));
        float ys = dot(scene, vec3(0.2627, 0.6780, 0.0593));
        float ootf = ys > 0.0 ? pow(ys, 0.2) : 0.0;
        return scene * ootf * (1000.0 / max(uSrcReference, 0.001));
    }
    return safePow(c, max(power, 1e-4));
}

vec3 applyInvEotf(vec3 c, int tf, float power) {
    c = sanitizeFinite(c);
    if (tf == 0)
        return linearToSrgb(c);
    if (tf == 1)
        return safePow(c, 1.0 / 2.2);
    if (tf == 2)
        return c;
    if (tf == 4) {
        vec3 l = clamp(c * max(uDstReference, 0.001) / 10000.0, 0.0, 1.0);
        vec3 p = pow(l, vec3(0.1593017578));
        return pow((vec3(0.8359375) + vec3(18.8515625) * p)
                   / (vec3(1.0) + vec3(18.6875) * p), vec3(78.84375));
    }
    if (tf == 5) {
        vec3 display = max(c * max(uDstReference, 0.001) / 1000.0, vec3(0.0));
        float yd = dot(display, vec3(0.2627, 0.6780, 0.0593));
        float invOotf = yd > 0.0 ? pow(yd, (1.0 - 1.2) / 1.2) : 0.0;
        vec3 scene = clamp(display * invOotf, 0.0, 1.0);
        vec3 low = sqrt(3.0 * scene);
        vec3 high = vec3(0.17883277)
                * log(max(12.0 * scene - vec3(0.28466892), vec3(1e-7)))
                + vec3(0.5599107);
        return mix(high, low, step(scene, vec3(1.0 / 12.0)));
    }
    return safePow(c, 1.0 / max(power, 1e-4));
}

vec3 toneMap(vec3 c) {
    float srcHeadroom = max(uSrcMaxLuminance / max(uSrcReference, 0.001), 1.0);
    float headroom = max(uDstMaxLuminance / max(uDstReference, 0.001), 1.0);
    bool srcIsHdr = (uSrcTf == 4 || uSrcTf == 5)
                    || (uSrcTf == 2 && srcHeadroom > 1.0 + 1e-4);
    bool needsToneMap = srcIsHdr || srcHeadroom > headroom + 1e-4
                        || (uSrcTf == 2 && uDstTf != 2);
    if (!needsToneMap)
        return c;
    float peakChannel = max(max(c.r, c.g), max(c.b, 0.0));
    float defaultKnee = max(0.8 * headroom, min(0.95, 0.95 * headroom));
    float tightKnee = 0.95 * headroom;
    float t = (uSrcTf == 2 && uDstTf == 2)
            ? clamp((srcHeadroom / headroom - 1.02) / 0.33, 0.0, 1.0)
            : 1.0;
    float knee = mix(tightKnee, defaultKnee, t);
    if (peakChannel <= knee)
        return c;
    float span = max(headroom - knee, 1e-5);
    float excess = peakChannel - knee;
    float mapped = knee + span * excess / (excess + span);
    return c * (mapped / max(peakChannel, 1e-6));
}

void shade() {
    vec4 texel = texture2D(uTexture, vTexCoord);
    vec3 rgb = mix(texel.rgb, texel.bgr, uSwizzle);
    float a = mix(1.0, texel.a, uHasAlpha);
    if (uColorConvert > 0.5) {
        vec3 straight = a > 1e-5 ? rgb / a : vec3(0.0);
        vec3 linear = applyEotf(straight, uSrcTf, uSrcPower);
        vec3 dst = applyInvEotf(toneMap(uColorMatrix * linear), uDstTf, uDstPower);
        rgb = dst * a;
    }
    gl_FragColor = vec4(rgb, a) * uAlpha;
}
