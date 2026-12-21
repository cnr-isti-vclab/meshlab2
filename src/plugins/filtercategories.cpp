#include "filtercategories.h"

#include <QHash>
#include <vector>

namespace {

struct Root {
    const char *name;
    const char *scope; // one line: what the root covers, from vocabulary.md §1
    QStringList subs;
};

// The ontology. Keep in step with docs/design/vocabulary.md §1 — that document
// carries the definitions and the discriminators for the borderline cases.
const std::vector<Root> &ontology()
{
    static const std::vector<Root> kOntology = {
        { "Meshing",
          "Changes tessellation or connectivity for its own sake",
          { QStringLiteral("Remeshing"), QStringLiteral("Simplification"),
            QStringLiteral("Subdivision"), QStringLiteral("Quad"),
            QStringLiteral("Boolean"), QStringLiteral("Deletion") } },
        { "Repair",
          "Fixes defects: makes an invalid or damaged mesh valid",
          { QStringLiteral("Duplicates"), QStringLiteral("Topology"),
            QStringLiteral("Degenerate"), QStringLiteral("Holes and Borders") } },
        { "Geometry",
          "Changes vertex positions or the layer matrix, connectivity untouched",
          { QStringLiteral("Transform"), QStringLiteral("Smoothing"),
            QStringLiteral("Alignment"), QStringLiteral("Deformation") } },
        { "Attribute",
          "Computes and stores per-element attribute data",
          { QStringLiteral("Normal"), QStringLiteral("Scalar"),
            QStringLiteral("Curvature"), QStringLiteral("Color"),
            QStringLiteral("Custom") } },
        { "Selection",
          "Changes selection state only",
          { QStringLiteral("by Attribute"), QStringLiteral("by Topology"),
            QStringLiteral("by Visibility"), QStringLiteral("Set Operations") } },
        { "Creation",
          "Produces a new layer",
          { QStringLiteral("Primitives"), QStringLiteral("Reconstruction"),
            QStringLiteral("Sampling"), QStringLiteral("Fabrication") } },
        { "Parametrization",
          "Creates or edits texture coordinates and atlas layout",
          { QStringLiteral("UV Creation"), QStringLiteral("UV Conversion"),
            QStringLiteral("Segmentation"), QStringLiteral("Atlas Packing"),
            QStringLiteral("Defragmentation") } },
        { "Texture",
          "Creates or edits texture images",
          { QStringLiteral("Assignment"), QStringLiteral("Conversion"),
            QStringLiteral("Packing"), QStringLiteral("Filtering") } },
        { "Transfer",
          "Moves an attribute to another element, layer or raster",
          { QStringLiteral("Within a Mesh"), QStringLiteral("Between Layers"),
            QStringLiteral("From Rasters") } },
        { "Measurement",
          "Reports values; does not modify the document",
          { QStringLiteral("Geometric"), QStringLiteral("Topological"),
            QStringLiteral("Statistics"), QStringLiteral("UV Mapping") } },
        { "Document",
          "Document structure and view state",
          { QStringLiteral("Layer"), QStringLiteral("Camera"),
            QStringLiteral("Render") } },
    };
    return kOntology;
}

const QHash<QString, QStringList> &bySubs()
{
    static const QHash<QString, QStringList> kMap = [] {
        QHash<QString, QStringList> m;
        for (const Root &r : ontology())
            m.insert(QString::fromLatin1(r.name), r.subs);
        return m;
    }();
    return kMap;
}

} // namespace

namespace FilterCategories {

QStringList roots()
{
    QStringList out;
    out.reserve(int(ontology().size()));
    for (const Root &r : ontology())
        out << QString::fromLatin1(r.name);
    return out;
}

QString scope(const QString &root)
{
    for (const Root &r : ontology())
        if (root == QLatin1String(r.name))
            return QString::fromLatin1(r.scope);
    return {};
}

QStringList subcategories(const QString &root)
{
    return bySubs().value(root);
}

bool isValid(const QString &path)
{
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty())
        return false;

    const int slash = trimmed.indexOf(QLatin1Char('/'));
    if (slash < 0)
        return bySubs().contains(trimmed);

    const QString root = trimmed.left(slash).trimmed();
    const QString sub = trimmed.mid(slash + 1).trimmed();
    // Only two levels exist, so a second separator is invalid by construction.
    if (sub.contains(QLatin1Char('/')))
        return false;
    const auto it = bySubs().constFind(root);
    return it != bySubs().constEnd() && it->contains(sub);
}

QStringList allPaths()
{
    QStringList out;
    for (const Root &r : ontology()) {
        const QString root = QString::fromLatin1(r.name);
        out << root;
        for (const QString &s : r.subs)
            out << root + QLatin1Char('/') + s;
    }
    return out;
}

} // namespace FilterCategories
