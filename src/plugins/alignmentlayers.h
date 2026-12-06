#pragma once

#include <QString>

#include <vector>

class Document;
class FilterParams;

// Which layers an alignment filter moves, and onto which it aligns them: the policy the
// alignment backends share (Open3D, OpenGR), so that their dialogs mean the same thing.
namespace AlignmentLayers {

// The reference of a moving group of layers: the layer the parameter `referenceMesh` names, or,
// where the filter offers it (`allowAllVisible`) and `useAllVisibleAsReference` is on, every other
// visible layer with vertices. Fails, with the message, when there is none or it is a moving one.
bool reference(const FilterParams &params, const Document &doc, const std::vector<int> &moving,
               bool allowAllVisible, std::vector<int> &reference, QString &error);

// The two visibility sets the parameters `movingSet` and `referenceSet` name, each as its layers
// with vertices (a layer without has nothing to align). Fails, with the message, when a set is
// missing, given twice, or has no such layer.
bool sets(const FilterParams &params, const Document &doc, std::vector<int> &moving,
          std::vector<int> &reference, QString &error);

} // namespace AlignmentLayers
