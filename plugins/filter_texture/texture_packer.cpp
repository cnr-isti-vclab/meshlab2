/****************************************************************************
* MeshLab                                                           o o     *
* Copyright(C) 2005 Visual Computing Lab - ISTI CNR                         *
* GPL-2.0-or-later                                                          *
****************************************************************************/

#include "texture_packer.hpp"

#include <QObject>
#include <algorithm>
#include <cmath>
#include <limits>

std::vector<vcg::Point2i> TexturePacker::layout(
    const std::vector<vcg::Point2i> &sizes,
    int outputCount,
    int gutter,
    VCGMesh &mesh,
    QString *error)
{
    if (error)
        error->clear();
    TexturePacker packer(sizes, outputCount, gutter, mesh, error);
    if (!packer.validate() || !packer.findPlacements())
        return {};
    packer.updateMeshUVs();
    std::vector<vcg::Point2i> containers;
    for (const Container &container : packer.m_containers)
        containers.push_back(container.size);
    return containers;
}

TexturePacker::TexturePacker(
    const std::vector<vcg::Point2i> &sizes,
    int outputCount,
    int gutter,
    VCGMesh &mesh,
    QString *error)
    : m_gutter(gutter), m_mesh(mesh), m_error(error)
{
    m_sources.reserve(sizes.size());
    for (const vcg::Point2i &size : sizes)
        m_sources.push_back({ size });

    if (outputCount <= 0)
        return;
    m_containers.resize(size_t(outputCount));
    for (int source = 0; source < int(m_sources.size()); ++source) {
        const int container = source % outputCount;
        m_sources[size_t(source)].container = container;
        m_containers[size_t(container)].sources.push_back(source);
    }
}

bool TexturePacker::fail(const QString &message)
{
    if (m_error)
        *m_error = message;
    return false;
}

bool TexturePacker::validate()
{
    if (m_sources.empty())
        return fail(QObject::tr("No source texture images were provided."));
    if (m_containers.empty() || m_containers.size() > m_sources.size())
        return fail(QObject::tr("The output texture count must be between 1 and %1.")
                        .arg(m_sources.size()));
    if (m_gutter < 0 || m_gutter > std::numeric_limits<int>::max() / 2)
        return fail(QObject::tr("The texture gutter is outside the supported range."));
    if (!m_mesh.face.IsWedgeTexCoordEnabled())
        return fail(QObject::tr("The mesh does not have per-wedge texture coordinates."));

    constexpr float tolerance = 1e-6f;
    for (int source = 0; source < int(m_sources.size()); ++source) {
        const vcg::Point2i &size = m_sources[size_t(source)].size;
        if (size.X() <= 0 || size.Y() <= 0)
            return fail(QObject::tr("Source texture %1 has no valid size.").arg(source));
        if (size.X() > std::numeric_limits<int>::max() - 2 * m_gutter
            || size.Y() > std::numeric_limits<int>::max() - 2 * m_gutter) {
            return fail(QObject::tr("Source texture %1 is too large to add the requested gutter.")
                            .arg(source));
        }
    }

    for (int faceIndex = 0; faceIndex < m_mesh.FN(); ++faceIndex) {
        const VCGFace &face = m_mesh.face[size_t(faceIndex)];
        // A face with no texture (vcglib's index -1) has nothing to move: it is left alone.
        if (face.IsD() || face.cWT(0).N() < 0)
            continue;
        const int source = face.cWT(0).N();
        if (source >= int(m_sources.size()))
            return fail(QObject::tr("Face %1 references invalid texture %2.")
                            .arg(faceIndex).arg(source));
        for (int corner = 0; corner < 3; ++corner) {
            const auto &uv = face.cWT(corner);
            if (uv.N() != source)
                return fail(QObject::tr("Face %1 references more than one texture.").arg(faceIndex));
            if (!std::isfinite(uv.U()) || !std::isfinite(uv.V())
                || uv.U() < -tolerance || uv.U() > 1.0f + tolerance
                || uv.V() < -tolerance || uv.V() > 1.0f + tolerance) {
                return fail(QObject::tr(
                    "Face %1 has UV coordinates outside [0,1]; repeated textures cannot be packed safely.")
                                .arg(faceIndex));
            }
        }
    }
    return true;
}

bool TexturePacker::findPlacements()
{
    const int maxInt = std::numeric_limits<int>::max();
    for (Container &container : m_containers) {
        std::vector<vcg::Point2i> sizes;
        sizes.reserve(container.sources.size());
        long double area = 0.0;
        for (const int source : container.sources) {
            const vcg::Point2i &size = m_sources[size_t(source)].size;
            const int width = size.X() + 2 * m_gutter;
            const int height = size.Y() + 2 * m_gutter;
            sizes.emplace_back(width, height);
            area += static_cast<long double>(width) * height;
        }

        const long double sideValue = std::ceil(std::sqrt(area));
        if (sideValue > maxInt)
            return fail(QObject::tr("Packed texture dimensions exceed the supported integer range."));
        vcg::Point2i trialSize(std::max(1, int(sideValue)), std::max(1, int(sideValue)));
        std::vector<vcg::Point2i> offsets;
        vcg::Point2i bounds;
        while (!vcg::RectPacker<float>::PackInt(sizes, trialSize, offsets, bounds)) {
            const long double grown = std::ceil(trialSize.X() * 1.1L);
            const int next = grown >= maxInt
                ? maxInt
                : std::max(trialSize.X() + 1, int(grown));
            if (next <= trialSize.X())
                return fail(QObject::tr("Unable to find a finite texture packing."));
            trialSize = vcg::Point2i(next, next);
        }

        container.size = bounds;
        for (int i = 0; i < int(offsets.size()); ++i)
            m_sources[size_t(container.sources[size_t(i)])].offset = offsets[size_t(i)];
    }
    return true;
}

void TexturePacker::updateMeshUVs()
{
    for (VCGFace &face : m_mesh.face) {
        if (face.IsD() || face.cWT(0).N() < 0)
            continue;
        const int sourceIndex = face.cWT(0).N();
        const Source &source = m_sources[size_t(sourceIndex)];
        const Container &container = m_containers[size_t(source.container)];
        const vcg::Point2i &size = source.size;
        const float x = float(source.offset.X() + m_gutter);
        const float yFromBottom =
            float(container.size.Y() - source.offset.Y() - m_gutter - size.Y());

        for (int corner = 0; corner < 3; ++corner) {
            auto &uv = face.WT(corner);
            uv.N() = source.container;
            uv.U() = (std::clamp(uv.U(), 0.0f, 1.0f) * size.X() + x)
                / container.size.X();
            uv.V() = (std::clamp(uv.V(), 0.0f, 1.0f) * size.Y() + yFromBottom)
                / container.size.Y();
        }
    }
}
