#pragma once

#include "uvlayer.h"

#include <QSizeF>
#include <QString>
#include <QStringList>

// Writes a UV layout as a pattern to print, cut, fold and glue: Export UV Flat Pattern to SVG. The geometry
// (cuts, seam pairs, folds, glue tabs, page packing) is vcglib's UVPattern and PackOnPages; this file
// only draws it.
namespace UvLayoutSvg {

struct Options
{
    bool trueSize = true;      // each chart at the mesh's own size; otherwise the UV square as is
    double mmPerUnit = 1;      // millimetres in one unit of the mesh coordinates (true size)
    double ratio = 1;          // drawn at 1:ratio (true size)
    QSizeF pageMm{210, 297};
    double marginMm = 10;
    double spacingMm = 3;      // between pieces (true size)
    double tabMm = 6;          // glue tab depth on paper; 0 for none (true size)
    double labelMm = 3;        // seam label height; 0 for none
    double minFoldDeg = 1;     // flatter folds are not drawn
};

struct Report
{
    QStringList files;
    int pieces = 0;
    int seamPairs = 0;
    int missingTabs = 0;       // seam pairs where no tab fitted on either side
    int skippedFaces = 0;      // faces of charts with no UV area or no 3D size, not drawn
    double maxStretch = 0;     // largest relative departure of an edge from its chart's scale
};

// Draws `mesh` (a UvLayer's copy, which this modifies: duplicate vertices are merged so that seams
// find their partners) into one SVG file per page, `path` itself for one page and `path` with
// _1, _2, ... before the suffix for more. Returns why it could not, or an empty string.
QString write(UvLayerUtils::UVMesh &mesh, const QString &path, const Options &options, Report &report);

} // namespace UvLayoutSvg
