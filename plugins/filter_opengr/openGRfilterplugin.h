#pragma once

#include "meshfilterplugin.h"

class MeshFilterPluginManager;

// Global registration with OpenGR (external/opengr): Super4PCS and 4PCS, which align point sets
// with no initial guess. See UPSTREAM.md.
class OpenGRFilterPlugin final : public MeshFilterPlugin
{
public:
    QString pluginId() const override;
    QString name() const override;
    MeshFilterRunResult runFilter(const QString &filterId, const FilterParams &params, Document &doc) const override;
};

void registerOpenGRFilterPlugin(MeshFilterPluginManager &pluginManager);
