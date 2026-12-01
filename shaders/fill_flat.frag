#version 440
#extension GL_GOOGLE_include_directive : enable

layout(std140, binding = 0) uniform buf {
    mat4 mvp;
    mat4 modelView;
    mat3 normalMatrix;
    vec4 bboxColor;
    vec4 pointColor;
    vec4 pointParams;
    vec4 wireColor;
    vec4 wireParams;
    vec4 fillColor;
    vec4 lightingParams;
    vec4 edgeColor;
    vec4 materialFlags;  // x=normalMode (2=tangent, 3=object), y=aoMode, z=roughnessMode + 8*channel, w=albedoMode
    vec4 materialParams; // x=param0 (normalScale/enhancement), y=occlusionStrength, z=roughnessFactor, w=material-id
    vec4 lightDir;        // view-space light direction (w unused)
    // Mesh-LOCAL clipping plane: a vertex survives when dot(vec4(pos,1), clipPlane) >= 0.
    // All zero disables clipping. Written at kUbufClipPlaneOffset.
    vec4 clipPlane;
    // rgb = the colour of the band where the surface meets the clipping plane, a = its
    // width in pixels. Zero width leaves the band undrawn.
    vec4 clipRim;
    // A raw scalar q becomes the color map coordinate clamp(q * scale + offset): (scale,
    // offset) for per-vertex values in xy, for per-face values in zw. Written at
    // kUbufQualityMapOffset; the shaders that do not sample the color map leave it out.
    vec4 qualityMap;
    // Not read here; declared so that pbrMaterial lands at its offset.
    vec4 edgeQualityMap;
    // The PBR material's metallic: x the factor; y where it is read, 0 nowhere (the factor
    // alone), else 1 + the channel of the roughness texture that holds it (1 the mean of R, G
    // and B, then R, G, B, A), as glTF packs the two in one image; z 1 when the layer's scalar
    // multiplies it. Written at kUbufPbrMaterialOffset.
    vec4 pbrMaterial;
} ub;

layout(location = 0) in vec3 vViewPos;
layout(location = 1) in vec4 v_meshColor;
layout(location = 2) in vec3 v_texInfo;
layout(location = 3) in float v_clipDistance;
layout(location = 4) in float v_scalar;

layout(binding = 1) uniform sampler2D albedoTex;
layout(binding = 2) uniform sampler2D qualityLutTex;
layout(binding = 3) uniform sampler2D normalTex;
layout(binding = 4) uniform sampler2D occlusionTex;
layout(binding = 5) uniform sampler2D roughnessTex;
layout(location = 0) out vec4 fragColor;

vec3 applyTangentSpaceNormalMap(vec3 baseNormal, vec2 uv)
{
    vec3 N = normalize(baseNormal);
    vec3 dp1 = dFdx(vViewPos);
    vec3 dp2 = dFdy(vViewPos);
    // The frame follows the mesh's own texture coordinates, whose v grows upwards (USD, glTF,
    // OBJ, and the MikkTSpace frame normal maps are baked in). `uv` is the sampling one,
    // with v flipped for the image rows, so its v derivatives change sign: without this
    // the bitangent points down, the green channel reads upside down, and the error turns
    // with each UV island, showing as steps along the seams.
    vec2 duv1 = dFdx(uv) * vec2(1.0, -1.0);
    vec2 duv2 = dFdy(uv) * vec2(1.0, -1.0);
    // Brought to unit size first: they shrink with the distance to the eye, the frame with
    // its square, and an absolute floor on it turned the map off in a close view (a 30 cm
    // rock, 1 mm away). The frame is normalized below, so this changes only the test.
    float dpMax2 = max(dot(dp1, dp1), dot(dp2, dp2));
    float duvMax2 = max(dot(duv1, duv1), dot(duv2, duv2));
    if (dpMax2 <= 0.0 || duvMax2 <= 0.0)
        return N;
    dp1 *= inversesqrt(dpMax2);
    dp2 *= inversesqrt(dpMax2);
    duv1 *= inversesqrt(duvMax2);
    duv2 *= inversesqrt(duvMax2);

    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    // That frame is the true one times the sign of the screen's handedness, since it leaves out
    // the division by the determinant: dFdy runs up the screen on OpenGL and down it on Metal,
    // Vulkan and D3D, where both T and B came out negated and every map turned by 180 degrees,
    // its bumps lit as dents. Which way (dp1, dp2) winds about the normal gives that sign back.
    // tests/render_probes/normal_map_orientation measures it.
    if (dot(cross(dp1, dp2), N) < 0.0) {
        T = -T;
        B = -B;
    }

    float t2 = dot(T, T);
    float b2 = dot(B, B);
    float scale2 = max(t2, b2);
    if (scale2 <= 1e-12)
        return N;
    float invScale = inversesqrt(scale2);
    T *= invScale;
    B *= invScale;
    vec3 mapN = texture(normalTex, uv).xyz * 2.0 - 1.0;
    mapN.xy *= ub.materialParams.x;
    mapN = normalize(mapN);
    return normalize(mat3(T, B, N) * mapN);
}

vec3 applyObjectSpaceNormalMap(vec3 baseNormal, vec2 uv)
{
    vec3 mapN = texture(normalTex, uv).xyz * 2.0 - 1.0;
    vec3 objectN = normalize(ub.normalMatrix * normalize(mapN));
    float strength = clamp(abs(ub.materialParams.x), 0.0, 1.0);
    return normalize(mix(normalize(baseNormal), objectN, strength));
}


// The band where this surface runs into the clipping plane. v_clipDistance is the
// signed distance to the plane, so fragments that survived are at 0 or above and the
// band is the sliver just above zero. fwidth turns that into a constant number of
// pixels: without it the band would be a hairline on a face edge-on to the plane and a
// wide smear on one nearly parallel to it, which is exactly backwards.
vec3 applyClipRim(vec3 color)
{
    float widthPx = ub.clipRim.a;
    if (widthPx <= 0.0)
        return color;
    float perPixel = fwidth(v_clipDistance);
    if (perPixel <= 0.0)
        return color;
    float band = smoothstep(widthPx * perPixel, 0.0, v_clipDistance);
    return mix(color, ub.clipRim.rgb, band);
}

// Unit vector from a point towards the eye. Rays leave a single eye in a perspective view,
// and run parallel in an orthographic one, where it is the same everywhere: (0, 0, 1) in
// view space. The main uniform block's lightDir.w says which.
vec3 towardsEye(vec3 viewPos)
{
    float len = length(viewPos);
    return (ub.lightDir.w > 0.5 || len < 1e-6) ? vec3(0.0, 0.0, 1.0) : -viewPos / len;
}

// The face's normal. The derivatives of the view position give one that always faces the viewer,
// whichever way the triangle is wound, so it is turned to the side the triangle shows
// (gl_FrontFacing): the front of a surface then has its normal towards the viewer and the back away
// from it, as with smooth shading. Without that the back would be lit like a front, and the lighting
// of the back (Single / Double / Fancy) would have nothing to tell them apart.
vec3 faceNormal()
{
    vec3 n = normalize(cross(dFdy(vViewPos), dFdx(vViewPos)));
    if (dot(n, towardsEye(vViewPos)) < 0.0)
        n = -n;
    return gl_FrontFacing ? n : -n;
}

#include "radiance_scaling.glsl"
#include "two_sided_lighting.glsl"
#include "pbr_environment.glsl"

float pbrMetallic(bool hasUv, vec2 uv)
{
    float metallic = clamp(ub.pbrMaterial.x, 0.0, 1.0);
    int channel = int(ub.pbrMaterial.y + 0.5) - 1;
    if (hasUv && channel >= 0) {
        vec4 m = texture(roughnessTex, uv);
        metallic *= channel == 1 ? m.r : channel == 2 ? m.g : channel == 3 ? m.b
            : channel == 4 ? m.a : dot(m.rgb, vec3(0.3333333));
    }
    if (ub.pbrMaterial.z > 0.5)
        metallic *= clamp(v_scalar, 0.0, 1.0);
    return metallic;
}

void main()
{
    vec3 baseColor = ub.fillColor.rgb;
    if (v_meshColor.a < -0.5) {
        // A raw scalar: the flag says per-vertex (-1) or per-face (-2).
        vec2 qualityMap = v_meshColor.a < -1.5 ? ub.qualityMap.zw : ub.qualityMap.xy;
        float t = clamp(v_meshColor.r * qualityMap.x + qualityMap.y, 0.0, 1.0);
        baseColor = texture(qualityLutTex, vec2(t, 0.5)).rgb;
    } else
        baseColor = mix(ub.fillColor.rgb, v_meshColor.rgb, clamp(v_meshColor.a, 0.0, 1.0));
    const bool hasUv = v_texInfo.z > 0.5;
    vec2 uv = vec2(v_texInfo.x, 1.0 - v_texInfo.y);
    int albedoMode = int(ub.materialFlags.w + 0.5);
    int normalMode = int(ub.materialFlags.x + 0.5);
    int aoMode = int(ub.materialFlags.y + 0.5);
    // materialFlags: each input's FillPbrTextureSource (0 none, 1 constant, 2 texture, 3 per
    // vertex, 4 per face, 5 scalar); the normal's 3 is an object-space map. z, the roughness,
    // adds 8 times the channel the material reads the texture from (0 the mean of R, G and B,
    // 1 R, 2 G, 3 B, 4 A).
    int roughnessFlags = int(ub.materialFlags.z + 0.5);
    int roughnessMode = roughnessFlags % 8;
    int roughnessChannel = roughnessFlags / 8;
    // The layer's scalar, for the inputs that read it: clamped, not remapped
    float scalarInput = clamp(v_scalar, 0.0, 1.0);
    // materialParams.w: 0 plain, 1 PBR, 2 plain with radiance scaling.
    bool enablePbr = ub.materialParams.w > 0.5 && ub.materialParams.w < 1.5;
    const bool rsEnabled = ub.materialParams.w > 1.5;
    if (enablePbr) {
        // pbrParams.w distinguishes Plain (0) from PBR (1) so we never clobber
        // per-vertex / per-face / quality colour when in plain fill mode.
        if (albedoMode == 0)
            baseColor = vec3(1.0);
        else if (albedoMode == 3 || albedoMode == 4)
            baseColor = v_meshColor.rgb; // the layer's colors, packed by the PBR variants
        else if (hasUv && albedoMode == 2)
            baseColor = texture(albedoTex, uv).rgb;
    } else if (hasUv && albedoMode == 2) {
        // Plain material with Texture color source.
        baseColor = texture(albedoTex, uv).rgb;
    }

    vec3 color = baseColor;
    if (ub.lightingParams.w > 0.5) {
        vec3 N = faceNormal();
        if (hasUv && normalMode == 2)
            N = applyTangentSpaceNormalMap(N, uv);
        else if (hasUv && normalMode == 3)
            N = applyObjectSpaceNormalMap(N, uv);

        vec3 L = normalize(ub.lightDir.xyz);
        vec3 V = towardsEye(vViewPos);
        vec3 H = normalize(L + V);
        vec3 sideTint;
        float diff = sidedDiffuse(dot(N, L), sideTint);

        float roughness = (roughnessMode == 0) ? 1.0 : max(0.02, ub.materialParams.z);
        if (hasUv && roughnessMode == 2) {
            vec4 roughSample = texture(roughnessTex, uv);
            float roughValue = roughnessChannel == 1 ? roughSample.r
                : roughnessChannel == 2 ? roughSample.g
                : roughnessChannel == 3 ? roughSample.b
                : roughnessChannel == 4 ? roughSample.a
                : dot(roughSample.rgb, vec3(0.3333333));
            roughness *= clamp(roughValue, 0.0, 1.0);
            roughness = clamp(roughness, 0.02, 1.0);
        } else if (roughnessMode == 5) {
            roughness = clamp(ub.materialParams.z * scalarInput, 0.02, 1.0);
        }

        float ao = 1.0;
        if (aoMode == 1) {
            ao = ub.materialParams.y;
        } else if (hasUv && aoMode == 2) {
            float aoSample = clamp(texture(occlusionTex, uv).r, 0.0, 1.0);
            ao = mix(1.0, aoSample, ub.materialParams.y);
        } else if (aoMode == 5) {
            ao = mix(1.0, scalarInput, ub.materialParams.y);
        }

        if (enablePbr) {
            // Lit from the side the viewer sees, whichever way the mesh is wound
            if (dot(N, V) < 0.0)
                N = -N;
            color = linearToDisplay(
                shadePbr(baseColor, N, V, L, roughness, pbrMetallic(hasUv, uv), ao));
        } else {
            const float kAmbient = 0.18;
            float ambient = kAmbient * ao;
            float specPower = mix(96.0, 8.0, roughness);
            float spec = pow(max(dot(N, H), 0.0), specPower);
            float specStrength = mix(0.18, 0.02, roughness);
            // The lighting before the albedo: what radiance scaling scales, so that the colour
            // source stays out of it. The specular term is added unscaled.
            float shade = ambient + (1.0 - kAmbient) * diff;
            float scaling = rsEnabled ? rsWarp(shade, rsCurvature()) : 1.0;
            // The colour of the light is the diffuse part's; the ambient stays white.
            vec3 lit = vec3(ambient) + ((1.0 - kAmbient) * diff) * sideTint;
            color = baseColor * (lit * scaling) + vec3(spec * specStrength);
        }
    } else if (rsEnabled) {
        // No lighting to scale: a constant value of one leaves the curvature alone, which is
        // curvature shading.
        color = baseColor * rsWarp(1.0, rsCurvature());
    }
    fragColor = vec4(applyClipRim(color), 1.0);
}
