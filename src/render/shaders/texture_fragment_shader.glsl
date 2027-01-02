varying vec2 vTexCoord;
uniform sampler2D uTexture;
uniform float uAlpha;
uniform float uSwizzle;
uniform float uHasAlpha;
#include "color_management.glsl"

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
