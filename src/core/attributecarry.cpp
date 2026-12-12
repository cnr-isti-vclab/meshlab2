#include "attributecarry.h"

#include <vcg/complex/algorithms/attribute_transfer.h>
#include <vcg/complex/append.h>

void replaceCarryingAttributes(VCGMesh &mesh, VCGMesh &rebuilt)
{
    if (mesh.vert.IsTexCoordEnabled() && !rebuilt.vert.IsTexCoordEnabled())
        rebuilt.vert.EnableTexCoord();
    if (mesh.face.IsWedgeTexCoordEnabled() && !rebuilt.face.IsWedgeTexCoordEnabled())
        rebuilt.face.EnableWedgeTexCoord();
    vcg::tri::Allocator<VCGMesh>::CompactEveryVector(mesh);
    if (mesh.fn > 0)
        vcg::tri::AttributeTransfer<VCGMesh>::FromClosestSurface(mesh, rebuilt);
    rebuilt.textures = mesh.textures;
    // MeshCopy clears `mesh` but keeps its attribute declarations, and copies the values of
    // those rebuilt has too: the transfer gave it every one.
    vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopy(mesh, rebuilt);
    rebuilt.Clear();
}
