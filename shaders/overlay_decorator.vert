#version 440
#extension GL_GOOGLE_include_directive : enable

layout(location = 0) in vec3 inPos;

layout(std140, binding = 0) uniform decoBuf {
    mat4 mvp;
    vec4 color;
    // Mesh-LOCAL clipping plane; see kUbufClipPlaneOffset. All zero disables clipping.
    vec4 clipPlane;
    // xy = 1 / the viewport size in pixels, for points drawn as quads; z = the point size in
    // pixels (selected vertices: the layer's setting), 0 for the default below.
    vec4 viewport;
} ub;

#ifdef POINT_QUADS
#include "point_quad.glsl"
#endif

// The size of the points this shader draws when viewport.z does not give one (decorator
// markers), in pixels.
const float kPointPixels = 6.0;

void main()
{
    float pointPixels = ub.viewport.z > 0.0 ? ub.viewport.z : kPointPixels;
    gl_ClipDistance[0] = dot(vec4(inPos, 1.0), ub.clipPlane);
    gl_Position = ub.mvp * vec4(inPos, 1.0);
#ifdef POINT_QUADS
    gl_Position = pointQuadPosition(gl_Position, pointPixels, ub.viewport.xy);
#else
    gl_PointSize = pointPixels;
#endif
}
