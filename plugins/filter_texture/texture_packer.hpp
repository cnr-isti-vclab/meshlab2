/****************************************************************************
* MeshLab                                                           o o     *
* Copyright(C) 2005 Visual Computing Lab - ISTI CNR                         *
* GPL-2.0-or-later                                                          *
****************************************************************************/

#pragma once

#include "vcgmesh.h"
#include <vcg/space/rect_packer.h>
#include <QString>
#include <vector>

// Lays whole texture images out in fewer containers and moves the mesh's wedge UVs and texture
// indices to them; a face with no texture (index -1) is left as it is. Only the layout: the
// images follow through TextureResampling, which copies them exactly, since every image only
// moves by a whole number of texels.
class TexturePacker
{
public:
    // sizes: one per texture index the faces use, in index order. Returns the containers' sizes,
    // empty on failure, error saying why.
    static std::vector<vcg::Point2i> layout(
        const std::vector<vcg::Point2i> &sizes,
        int outputCount,
        int gutter,
        VCGMesh &mesh,
        QString *error = nullptr);

private:
    struct Source {
        vcg::Point2i size;
        int container = -1;
        vcg::Point2i offset;
    };
    struct Container {
        vcg::Point2i size;
        std::vector<int> sources;
    };

    TexturePacker(
        const std::vector<vcg::Point2i> &sizes,
        int outputCount,
        int gutter,
        VCGMesh &mesh,
        QString *error);

    bool validate();
    bool findPlacements();
    void updateMeshUVs();
    bool fail(const QString &message);

    int m_gutter = 0;
    VCGMesh &m_mesh;
    QString *m_error = nullptr;
    std::vector<Source> m_sources;
    std::vector<Container> m_containers;
};
