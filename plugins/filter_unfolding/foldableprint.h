#pragma once

#include "meshfilterplugin.h"
#include "filterparam.h"

class Document;

// Create Foldable Print around Core (Print&Fold), on the current layer and the coreMesh layer.
MeshFilterRunResult createFoldablePrint(const FilterParams &params, Document &doc);
