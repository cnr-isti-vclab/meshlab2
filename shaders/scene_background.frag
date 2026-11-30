#version 440

// One backdrop draw: the gradient, or the environment map as seen from the eye.
layout(std140, binding = 0) uniform bg {
    vec4 bottomColor;
    vec4 topColor;
    // From the drawn plan's normalized device coordinates, at the far plane (z = 1), to a
    // homogeneous point whose direction from the eye is the view ray in the environment's
    // frame: the inverse projection, then the inverse of the view's rotation (the environment
    // is fixed to the scene), then the environment's own turn about +Y.
    mat4 ndcToEnvironment;
    // xy scale, zw offset: from the NDC of the viewport this draw covers to the NDC of the
    // plan's own viewport. They differ where one backdrop covers the whole target but the
    // scene is drawn in a tile of it.
    vec4 ndcMap;
    // x: 0 gradient, 1 environment; y: exposure multiplier; z: the mip level to sample.
    vec4 params;
} ub;

layout(binding = 1) uniform sampler2D environmentTex;

layout(location = 0) in vec2 vNdc;
layout(location = 0) out vec4 fragColor;

// Narkowicz's fit of the ACES filmic curve: rolls highlights off instead of clipping them.
vec3 toneMap(vec3 x)
{
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main()
{
    if (ub.params.x < 0.5) {
        const float t = clamp((vNdc.y + 1.0) * 0.5, 0.0, 1.0);
        fragColor = vec4(mix(ub.bottomColor.rgb, ub.topColor.rgb, t), 1.0);
        return;
    }
    const vec2 ndc = vNdc * ub.ndcMap.xy + ub.ndcMap.zw;
    const vec4 p = ub.ndcToEnvironment * vec4(ndc, 1.0, 1.0);
    const vec3 d = normalize(p.xyz / p.w);
    // The equirectangular convention of environmentmap.h. The lod is explicit: implicit
    // derivatives jump across the seam where atan wraps, and would pick the coarsest level
    // along a line of pixels there.
    const float pi = 3.14159265358979;
    const vec2 uv = vec2(0.5 + atan(d.x, -d.z) / (2.0 * pi), acos(clamp(d.y, -1.0, 1.0)) / pi);
    const vec3 radiance = textureLod(environmentTex, uv, ub.params.z).rgb * ub.params.y;
    // The rest of the frame is drawn in display values, so the linear radiance is tone mapped
    // and then encoded for display.
    fragColor = vec4(pow(toneMap(radiance), vec3(1.0 / 2.2)), 1.0);
}
