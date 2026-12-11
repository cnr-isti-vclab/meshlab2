#pragma once

#include "meshfilterplugin.h"

class MeshFilterPluginManager;

// The remeshing of ReMatching (Maggioli, Baieri, Rodola, Melzi 2024): a geodesic farthest-point
// sampling refined until its Voronoi cells give a proper intrinsic Delaunay triangulation.
// See UPSTREAM.md.
class ReMatchingFilterPlugin final : public MeshFilterPlugin
{
public:
    QString pluginId() const override;
    QString name() const override;
    MeshFilterRunResult runFilter(const QString &filterId, const FilterParams &params, Document &doc) const override;
};

void registerReMatchingFilterPlugin(MeshFilterPluginManager &pluginManager);
