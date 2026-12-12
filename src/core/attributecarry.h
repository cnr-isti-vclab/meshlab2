#pragma once

#include "vcgmesh.h"

// Replaces the elements of `mesh` with those of `rebuilt`, each new element taking the attributes
// of the closest point of the surface it replaces (vcg::tri::AttributeTransfer): colors, scalars
// (current and stored), texture coordinates and the textures themselves. For a filter whose
// algorithm returns a new surface with no record of where its elements came from -- an external
// remesher, a subdivision run on a polygon mesh type -- so that what the layer had survives
// instead of being reset (docs/design/proposals/attribute_preservation.md). `rebuilt` is
// consumed. Positions and connectivity are rebuilt's; normals are left for the caller to update.
void replaceCarryingAttributes(VCGMesh &mesh, VCGMesh &rebuilt);
