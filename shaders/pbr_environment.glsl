// The PBR material: metallic-roughness shading lit by the environment map, with the headlight
// as an optional extra light. Shared by fill_smooth.frag and fill_flat.frag.
//
// The environment's diffuse light comes from 9 spherical-harmonic coefficients, its specular
// light from a cube map pre-filtered per roughness (one mip level each), both computed once
// per map on the CPU (computeEnvironmentLighting, environmentmap.h). The split-sum's BRDF
// table is replaced by Karis's analytic fit ("Physically Based Shading on Mobile", 2014).
//
// Colors come in as display values, as everywhere else in the renderer, and are decoded to
// linear for the lighting; the result is tone mapped and encoded back.

layout(std140, binding = 6) uniform env {
    // Irradiance / pi, in the environment's frame; see EnvironmentLighting::sh.
    vec4 sh[9];
    // From view space to the environment's frame: the inverse of the view's rotation, then the
    // environment's own turn. The environment is fixed to the scene.
    mat4 viewToEnvironment;
    // x: the environment's intensity; y: the headlight's; z: the highest mip level of the cube
    // map (roughness 1); w: the exposure multiplier, 2^stops.
    vec4 params;
} envUb;

layout(binding = 7) uniform samplerCube environmentCube;

vec3 displayToLinear(vec3 c)
{
    return pow(max(c, vec3(0.0)), vec3(2.2));
}

// Narkowicz's fit of the ACES filmic curve, as the environment background uses, then the
// display encoding.
vec3 linearToDisplay(vec3 x)
{
    x = clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
    return pow(x, vec3(1.0 / 2.2));
}

vec3 toEnvironment(vec3 viewDir)
{
    return normalize((envUb.viewToEnvironment * vec4(viewDir, 0.0)).xyz);
}

vec3 environmentIrradiance(vec3 n)
{
    vec3 e = envUb.sh[0].rgb * 0.282095
        + envUb.sh[1].rgb * (0.488603 * n.y)
        + envUb.sh[2].rgb * (0.488603 * n.z)
        + envUb.sh[3].rgb * (0.488603 * n.x)
        + envUb.sh[4].rgb * (1.092548 * n.x * n.y)
        + envUb.sh[5].rgb * (1.092548 * n.y * n.z)
        + envUb.sh[6].rgb * (0.315392 * (3.0 * n.z * n.z - 1.0))
        + envUb.sh[7].rgb * (1.092548 * n.x * n.z)
        + envUb.sh[8].rgb * (0.546274 * (n.x * n.x - n.y * n.y));
    return max(e, vec3(0.0));
}

// The scale and bias the split sum applies to F0, for a perceptual roughness and n.v.
vec2 environmentBrdf(float roughness, float nDotV)
{
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * nDotV)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}

// Linear radiance towards the eye, exposure applied, before tone mapping. N, V and L are unit
// vectors in view space; N faces the viewer.
vec3 shadePbr(vec3 baseColorDisplay, vec3 N, vec3 V, vec3 L, float roughness, float metallic, float ao)
{
    vec3 base = displayToLinear(baseColorDisplay);
    float nDotV = max(dot(N, V), 1e-4);
    vec3 f0 = mix(vec3(0.04), base, metallic);
    vec3 diffuseColor = base * (1.0 - metallic);

    vec3 irradiance = environmentIrradiance(toEnvironment(N));
    vec3 prefiltered = textureLod(environmentCube, toEnvironment(reflect(-V, N)),
                                  roughness * envUb.params.z).rgb;
    vec2 ab = environmentBrdf(roughness, nDotV);
    // Single-scattering GGX loses the light that bounces more than once between microfacets,
    // which darkens rough metals: a white rough metal under a uniform sky came out at about
    // half the sky. Fdez-Aguera's compensation ("A Multiple-Scattering Microfacet Model for
    // Real-Time Image-based Lighting", JCGT 2019) adds it back from the same scale and bias.
    vec3 singleScatter = f0 * ab.x + ab.y;
    float energy = ab.x + ab.y;
    vec3 fAverage = f0 + (1.0 - f0) / 21.0;
    vec3 multiScatter = singleScatter * fAverage / (1.0 - (1.0 - energy) * fAverage) * (1.0 - energy);
    vec3 color = (diffuseColor * irradiance + prefiltered * (singleScatter + multiScatter))
        * (ao * envUb.params.x);

    // The headlight, a white directional light of radiance params.y * pi: at 1 it lights a
    // white diffuse surface facing it to 1, as a uniform environment of 1 does.
    float nDotL = dot(N, L);
    if (envUb.params.y > 0.0 && nDotL > 0.0) {
        float alpha = max(roughness * roughness, 0.002);
        float a2 = alpha * alpha;
        vec3 H = normalize(L + V);
        float nDotH = max(dot(N, H), 0.0);
        float d = nDotH * nDotH * (a2 - 1.0) + 1.0;
        float D = a2 / (3.14159265 * d * d);
        // Height-correlated Smith visibility
        float vis = 0.5 / (nDotL * sqrt(nDotV * nDotV * (1.0 - a2) + a2)
                           + nDotV * sqrt(nDotL * nDotL * (1.0 - a2) + a2));
        vec3 F = f0 + (1.0 - f0) * pow(1.0 - max(dot(V, H), 0.0), 5.0);
        vec3 direct = (1.0 - F) * diffuseColor / 3.14159265 + D * vis * F;
        color += direct * (nDotL * envUb.params.y * 3.14159265);
    }
    return color * envUb.params.w;
}
