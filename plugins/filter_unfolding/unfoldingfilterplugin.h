#pragma once

#include "meshfilterplugin.h"
#include "filterparam.h"

class MeshFilterPluginManager;

// Unfolding into paper-craft nets, rigid or by Surface Flows, on Zawallich's solver (upstream/, see UPSTREAM.md),
// and foldable prints around a convex core (Print&Fold, foldableprint.cpp).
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
