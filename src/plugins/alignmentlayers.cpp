#include "alignmentlayers.h"

#include "document.h"
#include "filterparam.h"

#include <QObject>

#include <algorithm>

namespace AlignmentLayers {

bool reference(const FilterParams &params, const Document &doc, const std::vector<int> &moving,
               bool allowAllVisible, std::vector<int> &reference, QString &error)
{
    const auto isMoving = [&moving](int layer) {
        return std::find(moving.begin(), moving.end(), layer) != moving.end();
    };
    reference.clear();
    if (allowAllVisible && params.getBool(QStringLiteral("useAllVisibleAsReference"), false)) {
        for (int i = 0; i < doc.meshCount(); ++i)
            if (!isMoving(i) && doc.mesh(i).visible && doc.mesh(i).mesh.VN() > 0)
                reference.push_back(i);
        if (reference.empty()) {
            error = QObject::tr("Use All Visible Layers as Reference is on, but no layer other than the current "
                                "one is visible.");
            return false;
        }
        return true;
    }
    const int index = params.getMesh(QStringLiteral("referenceMesh"), doc.currentMeshIndex());
    if (index < 0 || index >= doc.meshCount()) {
        error = QObject::tr("Registration requires two valid layers.");
        return false;
    }
    if (isMoving(index)) {
        error = QObject::tr("Registration requires two different layers.");
        return false;
    }
    reference.push_back(index);
    return true;
}

bool sets(const FilterParams &params, const Document &doc, std::vector<int> &moving,
          std::vector<int> &reference, QString &error)
{
    const int movingSet = doc.indexOfVisibilitySet(params.getString(QStringLiteral("movingSet")));
    const int referenceSet = doc.indexOfVisibilitySet(params.getString(QStringLiteral("referenceSet")));
    if (movingSet < 0 || referenceSet < 0) {
        error = QObject::tr("Align Sets needs two existing visibility sets.");
        return false;
    }
    if (movingSet == referenceSet) {
        error = QObject::tr("Align Sets needs two different sets: '%1' was given twice.")
                    .arg(doc.visibilitySets()[size_t(movingSet)].name);
        return false;
    }
    const auto layersWithPoints = [&doc](int set) {
        std::vector<int> layers;
        for (const int layer : doc.visibilitySetMeshIndices(set))
            if (doc.mesh(layer).mesh.VN() > 0)
                layers.push_back(layer);
        return layers;
    };
    moving = layersWithPoints(movingSet);
    reference = layersWithPoints(referenceSet);
    if (moving.empty() || reference.empty()) {
        error = QObject::tr("The set '%1' has no layer with vertices.")
                    .arg(doc.visibilitySets()[size_t(moving.empty() ? movingSet : referenceSet)].name);
        return false;
    }
    return true;
}

} // namespace AlignmentLayers
