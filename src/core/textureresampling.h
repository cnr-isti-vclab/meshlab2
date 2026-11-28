#pragma once

#include "document.h"

#include <vcg/complex/algorithms/parametrization/texture_resampling.h>

#include <QSize>
#include <QStringList>

#include <functional>
#include <vector>

// Carrying a layer's materials from one parametrization to another
// (docs/design/proposals/texture_resampling.md): the MeshLab side of
// vcg::tri::TextureResampling, which finds for every texel of the new images where its content
// was; this reads and writes the images, for every map of every material.
namespace TextureResampling {

using OldWedges = vcg::tri::TextureResampling<VCGMesh>::OldWedges;

// The parametrization a layer's faces hold now -- each face's wedge coordinates and texture
// index -- kept by a filter before it gives them new ones.
std::vector<OldWedges> captureParametrization(const VCGMesh &mesh);

struct Report
{
    qint64 exactTexels = 0;     // copied as they were
    qint64 sampledTexels = 0;   // sampled bilinearly at a fractional position
    QStringList notes;          // what the log should say: materials merged, maps neutral-filled
};

// Carries every map of every material of entry from the parametrization `old`
// (captureParametrization, before the change) to the one its faces hold now. There is one new
// material slot per texture index the faces use: its name and factors are those of the old
// material most of its faces came from, and it has every kind of map any of them had. Its base
// color image has the size newBaseSize(slot) gives (empty: the size of that old material's base
// color); each other map keeps its size relative to the base color. A texel that moved by a
// rotation of a multiple of 90 degrees and a whole number of texels is copied exactly, any other
// is sampled bilinearly; a tangent-space normal map is re-expressed in the new tangent frame.
// Texels no face covers are filled by push-pull. The layer's images and materials are replaced;
// returns false, with error, when an old image cannot be read.
bool resampleMaterials(Document::MeshEntry &entry, const std::vector<OldWedges> &old,
                       const std::function<QSize(int)> &newBaseSize, Report &report, QString &error);

} // namespace TextureResampling
