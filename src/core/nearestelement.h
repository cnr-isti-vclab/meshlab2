#pragma once

#include "vcgmesh.h"

#include <vcg/space/distance3.h>
#include <vcg/space/triangle3.h>

#include <limits>

// The element of a mesh nearest to a point, by a scan. For one query -- a point typed into a
// filter, a click -- the scan costs less than building a spatial index.

// Null when the mesh has no vertex.
inline VCGVertex *nearestVertex(VCGMesh &mesh, const vcg::Point3f &p)
{
    VCGVertex *best = nullptr;
    float bestSquared = std::numeric_limits<float>::max();
    for (VCGVertex &v : mesh.vert) {
        if (v.IsD())
            continue;
        const float squared = vcg::SquaredDistance(p, v.cP());
        if (squared < bestSquared) {
            bestSquared = squared;
            best = &v;
        }
    }
    return best;
}

// Null when no face is nearer than `distance`, which becomes the distance of the one found.
inline const VCGFace *nearestFace(const VCGMesh &mesh, const vcg::Point3f &p, float &distance)
{
    const VCGFace *best = nullptr;
    for (const VCGFace &f : mesh.face) {
        if (f.IsD())
            continue;
        float d = 0.0f;
        vcg::Point3f closest;
        vcg::TrianglePointDistance(vcg::Triangle3<float>(f.cP(0), f.cP(1), f.cP(2)), p, d, closest);
        if (d < distance) {
            distance = d;
            best = &f;
        }
    }
    return best;
}
