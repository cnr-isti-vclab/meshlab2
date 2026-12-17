#pragma once

#include "meshfilterplugin.h"
#include "filterparam.h"

class MeshFilterPluginManager;

// Rigid unfolding into paper-craft nets, on Zawallich's tabu search (upstream/, see UPSTREAM.md).
class UnfoldingFilterPlugin final : public MeshFilterPlugin
{
public:
    QString pluginId() const override;
    QString name() const override;
    MeshFilterRunResult runFilter(
        const QString &filterId,
        const FilterParams &params,
        Document &doc) const override;
};

void registerUnfoldingFilterPlugin(MeshFilterPluginManager &pluginManager);
