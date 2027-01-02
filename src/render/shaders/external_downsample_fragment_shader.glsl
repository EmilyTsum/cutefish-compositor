varying vec2 vTexCoord;
uniform samplerExternalOES uTexture;
uniform float uAlpha;
uniform float uHasAlpha;
uniform vec2 uTexStepX;
uniform vec2 uTexStepY;
uniform int uGridSize;
uniform vec2 uUvMin;
uniform vec2 uUvMax;
#include "color_management.glsl"

void shade() {
    vec4 sum = vec4(0.0);
    for (int iy = 0; iy < 4; ++iy) {
        for (int ix = 0; ix < 4; ++ix) {
            if (ix >= uGridSize || iy >= uGridSize)
                continue;
            float ox = (float(ix) + 0.5) / float(uGridSize) - 0.5;
            float oy = (float(iy) + 0.5) / float(uGridSize) - 0.5;
            vec2 uv = clamp(vTexCoord + uTexStepX * ox + uTexStepY * oy, uUvMin, uUvMax);
            vec4 texel = texture2D(uTexture, uv);
            float a = mix(1.0, texel.a, uHasAlpha);
            vec3 linear = texel.rgb;
            if (uSrcTf != 2) {
                vec3 straight = a > 1e-5 ? texel.rgb / a : vec3(0.0);
                linear = applyEotf(straight, uSrcTf, uSrcPower) * a;
            }
            sum += vec4(linear, a);
        }
    }
    vec4 avg = sum / float(uGridSize * uGridSize);
    vec3 rgb = avg.a > 1e-5 ? avg.rgb / avg.a : vec3(0.0);
    if (uColorConvert > 0.5)
        rgb = applyInvEotf(toneMap(uColorMatrix * rgb), uDstTf, uDstPower);
    else if (uSrcTf != 2)
        rgb = applyInvEotf(rgb, uSrcTf, uSrcPower);
    gl_FragColor = vec4(rgb * avg.a, avg.a) * uAlpha;
}
