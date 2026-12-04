/****************************************************************************
* Radiance Scaling — gradient buffer pass for points                       *
*                                                                           *
* The points counterpart of fill_radscale_buf.frag: renders the same        *
* (gx, gy, logZ, linearZ) into the same buffer, from the point's own normal, so *
* that a point cloud is read by the radiance-scaling option of              *
* overlay_points.frag exactly as a surface is by the fill shaders. Run with *
* overlay_points.vert.                                                      *
****************************************************************************/
#version 440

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
    vec4 materialFlags;
    vec4 materialParams;
    vec4 lightDir;
    // Mesh-LOCAL clipping plane: a vertex survives when dot(vec4(pos,1), clipPlane) >= 0.
    // All zero disables clipping. Written at kUbufClipPlaneOffset.
    vec4 clipPlane;
    // rgb = the colour of the band where the surface meets the clipping plane, a = its
    // width in pixels. Zero width leaves the band undrawn.
    vec4 clipRim;
    // Read by the paired fragment shader (see there); a linked stage must declare the
    // block the same way.
    vec4 qualityMap;
} ub;

layout(location = 0) in vec4 vMeshColor;      // unused; present for vertex stage compat
layout(location = 1) in vec4 vNormalAndFlag;  // view-space normal, a > 0.5 when the point has one
layout(location = 2) in vec3 vViewPos;
#ifdef POINT_QUADS
layout(location = 3) in vec2 vPointCoord;   // the dot's gl_PointCoord (point_quad.glsl)
#endif

layout(location = 0) out vec4 fragColor;      // (gx, gy, logZ, linearZ)

void main()
{
    // The same round dot overlay_points.frag draws.
    #ifdef POINT_QUADS
    vec2 coord = vPointCoord - vec2(0.5);
#else
    vec2 coord = gl_PointCoord - vec2(0.5);
#endif
    if (dot(coord, coord) > 0.25)
        discard;

    // A point without a normal is a flat patch facing the viewer: it occludes, and has no
    // curvature of its own. Normals are two-sided, as in the lighting of the points.
    vec3 n = vec3(0.0, 0.0, 1.0);
    if (vNormalAndFlag.a > 0.5 && length(vNormalAndFlag.xyz) > 1e-6) {
        n = normalize(vNormalAndFlag.xyz);
        if (n.z < 0.0)
            n = -n;
    }

    if (ub.pointParams.y > 0.5) {
        fragColor = vec4(n, -vViewPos.z);
        return;
    }

    // Same encoding as the fill pass.
    const float eps            = 0.01;
    const float foreshortening = 0.4;
    float gs = pow(max(n.z, eps), -foreshortening);
    fragColor = vec4(-n.x * gs, -n.y * gs, log(max(-vViewPos.z, 0.001)), -vViewPos.z);
}
