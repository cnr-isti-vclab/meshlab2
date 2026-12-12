#pragma once

#include "meshfilterplugin.h"
#include "filterparam.h"

class MeshFilterPluginManager;

// Filters on Hugues Hoppe's Mesh Processing Library, vendored in upstream/ (UPSTREAM.md) and reached only
// through hoppebridge.h.
class HoppeFilterPlugin final : public MeshFilterPlugin
{
public:
    QString pluginId() const override;
    QString name() const override;
    MeshFilterRunResult runFilter(
        const QString &filterId,
        const FilterParams &params,
        Document &doc) const override;
};

void registerHoppeFilterPlugin(MeshFilterPluginManager &pluginManager);
