#include "zipperingfilterplugin.h"

#include "document.h"
#include "filterparam.h"
#include "helperprocess.h"
#include "meshfilterpluginmanager.h"
#include "meshscalars.h"

#include <vcg/complex/algorithms/clean.h>
#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/append.h>
#include <wrap/io_trimesh/export_ply.h>
#include <wrap/io_trimesh/import_ply.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace {

constexpr QLatin1StringView kFilter("reconstruct_surface_by_zippering");
using Mask = vcg::tri::io::Mask;
using PlyImport = vcg::tri::io::ImporterPLY<VCGMesh>;
using PlyExport = vcg::tri::io::ExporterPLY<VCGMesh>;

MeshFilterRunResult fail(const QString &message)
{
    MeshFilterRunResult result;
    result.errorMessage = message;
    return result;
}

void progress(Document &doc, int value, const QByteArray &text)
{
    if (vcg::CallBackPos *callback = doc.progressCallback())
        (*callback)(value, text.constData());
}

QString helperProgram()
{
    QString name = QStringLiteral("meshlab-zipper");
#ifdef Q_OS_WIN
    name += QStringLiteral(".exe");
#endif
    const QString wheelDirectory = qEnvironmentVariable("MESHLAB2_ZIPPER_HELPER_DIR");
    if (!wheelDirectory.isEmpty())
        return QDir(wheelDirectory).absoluteFilePath(name);

    const QDir application(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MACOS
    const QString bundled = application.absoluteFilePath(QStringLiteral("../Helpers/zippering/") + name);
#else
    const QString bundled = application.absoluteFilePath(QStringLiteral("zippering/bin/") + name);
#endif
    if (QFileInfo(bundled).isExecutable())
        return QDir::cleanPath(bundled);
    return QStringLiteral(MESHLAB2_ZIPPER_BUILD_HELPER);
}

// ZipPack runs in its own process. Relative ASCII names also fit its fixed-size scan name.
bool runHelper(Document &doc, const QDir &directory, const QString &program,
               const QStringList &arguments, const QStringList &markers,
               int begin, int end, QString &error)
{
    HelperProcess::Request request;
    request.program = program;
    request.arguments = arguments;
    request.workingDirectory = directory.absolutePath();
    request.label = QStringLiteral("ZipPack");
    request.stageMarkers = markers;
    request.progressBegin = begin;
    request.progressEnd = end;
    if (!HelperProcess::run(request, doc, error))
        return false;
    if (!QFileInfo(directory.filePath(arguments.at(2))).size()) {
        error = QObject::tr("ZipPack did not write the expected mesh.");
        return false;
    }
    return true;
}

// The shortest edge of each sampled triangle avoids treating a range-grid diagonal as spacing.
void sampleEdges(const VCGMesh &mesh, std::vector<float> &lengths)
{
    constexpr size_t sampleBudget = 4096;
    const size_t stride = std::max<size_t>(1, (mesh.face.size() + sampleBudget - 1) / sampleBudget);
    for (size_t i = 0; i < mesh.face.size(); i += stride) {
        const auto &face = mesh.face[i];
        const float shortest = std::min({(face.cP(0) - face.cP(1)).Norm(),
                                        (face.cP(1) - face.cP(2)).Norm(),
                                        (face.cP(2) - face.cP(0)).Norm()});
        if (shortest > 0.0f && std::isfinite(shortest))
            lengths.push_back(shortest);
    }
}

// Apply layer coordinates on a temporary mesh and exchange only the quantities ZipPack uses.
QString writeScan(const Document::MeshEntry &entry, const QString &path, bool useConfidence,
                  bool estimateSpacing, std::vector<float> &lengths, double &maxCoordinate,
                  bool &closed)
{
    VCGMesh mesh;
    vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopyConst(mesh, entry.mesh);
    Document::transformMeshGeometry(mesh, entry.transform);
    for (const auto &vertex : mesh.vert)
        for (int axis = 0; axis < 3; ++axis) {
            const double coordinate = vertex.cP()[axis];
            if (!std::isfinite(coordinate))
                return QObject::tr("Layer '%1' has a non-finite transformed vertex.").arg(entry.name);
            maxCoordinate = std::max(maxCoordinate, std::abs(coordinate));
        }
    if (estimateSpacing)
        sampleEdges(mesh, lengths);
    int edges = 0, borderEdges = 0, nonManifoldEdges = 0;
    vcg::tri::Clean<VCGMesh>::CountEdgeNum(mesh, edges, borderEdges, nonManifoldEdges);
    closed = borderEdges == 0;

    vcg::tri::io::PlyInfo info;
    info.mask = Mask::IOM_VERTCOORD | Mask::IOM_FACEINDEX;
    if (useConfidence && (entry.ioMask & Mask::IOM_VERTQUALITY)) {
        auto confidence =
            vcg::tri::Allocator<VCGMesh>::GetPerVertexAttribute<float>(mesh, "zipper_confidence");
        for (const auto &vertex : mesh.vert) {
            const float value = vertex.cQ();
            if (!(value >= 0.0f && value <= 1.0f))
                return QObject::tr("Layer '%1' has a vertex confidence outside [0, 1].").arg(entry.name);
            confidence[vertex] = value;
        }
        info.AddPerVertexFloatAttribute("zipper_confidence", "confidence");
    }
    const int code = PlyExport::Save(mesh, QFile::encodeName(path).constData(), true, info);
    return code ? QObject::tr("Cannot export zippering input '%1': %2")
                      .arg(entry.name, QString::fromLatin1(PlyExport::ErrorMsg(code))) : QString{};
}

} // namespace

QString ZipperingFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.zippering");
}

QString ZipperingFilterPlugin::name() const
{
    return QObject::tr("Stanford Zippering");
}

MeshFilterRunResult ZipperingFilterPlugin::runFilter(
    const QString &filterId, const FilterParams &params, Document &doc) const
{
    if (filterId != kFilter)
        return fail(QObject::tr("Unknown zippering filter."));

    std::vector<int> layers;
    for (int i = 0; i < doc.meshCount(); ++i) {
        const auto &entry = doc.mesh(i);
        if (!entry.visible)
            continue;
        if (entry.mesh.FN() == 0)
            return fail(QObject::tr("Visible layer '%1' must contain triangles.").arg(entry.name));
        layers.push_back(i);
    }
    if (layers.size() < 2)
        return fail(QObject::tr("Zippering requires at least two visible triangle layers."));
    const bool consensus = params.getBool(QStringLiteral("consensusGeometry"));
    // The consensus process keeps the merged mesh and all source scans in ZipPack's scan table.
    if (consensus && layers.size() > 199)
        return fail(QObject::tr("Consensus geometry supports up to 199 input layers."));

    const QString program = helperProgram();
    if (!QFileInfo(program).isExecutable())
        return fail(QObject::tr("The bundled ZipPack helper could not be found."));
    QTemporaryDir temporary;
    if (!temporary.isValid())
        return fail(QObject::tr("Cannot create a temporary directory for zippering."));
    const QDir directory(temporary.path());
    const bool useConfidence = params.getBool(QStringLiteral("useVertexConfidence"));
    double spacing = params.getDouble(QStringLiteral("sampleSpacing"));
    std::vector<float> lengths;
    double maxCoordinate = 0.0;
    QStringList scans;
    QStringList closedLayers;
    for (size_t i = 0; i < layers.size(); ++i) {
        progress(doc, int(10 * i / layers.size()), QObject::tr("Preparing scan layers…").toUtf8());
        if (doc.isOperationCancelRequested())
            return fail(QObject::tr("Zippering was interrupted."));
        const QString file = QStringLiteral("scan_%1.ply").arg(i);
        bool closed = false;
        const QString error = writeScan(doc.mesh(layers[i]), directory.filePath(file), useConfidence,
                                        spacing == 0.0, lengths, maxCoordinate, closed);
        if (!error.isEmpty())
            return fail(error);
        if (closed)
            closedLayers.append(QStringLiteral("'%1'").arg(doc.mesh(layers[i]).name));
        scans.append(file);
    }
    if (spacing == 0.0 && !lengths.empty()) {
        const auto middle = lengths.begin() + lengths.size() / 2;
        std::nth_element(lengths.begin(), middle, lengths.end());
        spacing = *middle;
    }
    // ZipPack converts scaled point coordinates to integer spatial hash cells.
    if (!(spacing > 0.0) || !std::isfinite(1.0f / float(spacing))
        || maxCoordinate / spacing > 1e9)
        return fail(QObject::tr("Sample spacing must be positive and suitable for the scan coordinates."));
    // ZipPack eats redundant triangles from the borders inward (eat_edge_pair), so a closed
    // layer is never trimmed and the layers it overlaps are eaten instead.
    QString closedWarning;
    if (!closedLayers.isEmpty())
        closedWarning = QObject::tr("Warning: no border in %1. Zippering trims overlaps starting from the borders, "
                                    "so a closed layer is kept whole and replaces the layers it overlaps. Keep only "
                                    "the part you need of it, plus a small overlap; see the filter help.")
                            .arg(closedLayers.join(QStringLiteral(", ")));
    const auto failMerge = [&closedWarning](const QString &message) {
        return fail(closedWarning.isEmpty() ? message : message + QLatin1Char('\n') + closedWarning);
    };
    const QString resolution = QString::number(spacing, 'g', 12);

    QString error;
    QString current = scans.front();
    const qsizetype mergeCount = scans.size() - 1;
    const int mergeRange = consensus ? 65 : 85;
    for (qsizetype i = 1; i < scans.size(); ++i) {
        const int begin = 10 + int((i - 1) * mergeRange / mergeCount);
        const int end = 10 + int(i * mergeRange / mergeCount);
        const QString next = QStringLiteral("merged_%1.ply").arg(i);
        progress(doc, begin, QObject::tr("Zippering scan %1 of %2…").arg(i + 1).arg(scans.size()).toUtf8());
        if (doc.isOperationCancelRequested())
            return fail(QObject::tr("Zippering was interrupted."));
        if (!runHelper(doc, directory, program, {QStringLiteral("merge"), resolution, next, current, scans.at(i)},
                       {QStringLiteral("Removing redundant triangles"), QStringLiteral("Clipping the seam"),
                        QStringLiteral("Cleaning the seam")}, begin, end, error))
            return failMerge(error);
        if (i > 1)
            QFile::remove(directory.filePath(current));
        current = next;
    }
    if (consensus) {
        const QString refined = QStringLiteral("consensus.ply");
        const QStringList arguments = QStringList{QStringLiteral("consensus"), resolution, refined, current} + scans;
        if (!runHelper(doc, directory, program, arguments,
                       {QStringLiteral("Computing consensus geometry"), QStringLiteral("Consensus complete")},
                       75, 95, error))
            return fail(error);
        current = refined;
    }

    progress(doc, 95, QObject::tr("Importing the zippered surface…").toUtf8());
    if (doc.isOperationCancelRequested())
        return fail(QObject::tr("Zippering was interrupted."));
    VCGMesh output;
    int mask = 0;
    const int code = PlyImport::Open(output, QFile::encodeName(directory.filePath(current)).constData(), mask);
    if (code != 0)
        return fail(QObject::tr("Cannot import the ZipPack result: %1")
                    .arg(QString::fromLatin1(PlyImport::ErrorMsg(code))));
    if (output.FN() == 0)
        return failMerge(QObject::tr("ZipPack produced no triangles."));
    for (const auto &vertex : output.vert)
        if (!std::isfinite(vertex.cP()[0]) || !std::isfinite(vertex.cP()[1]) || !std::isfinite(vertex.cP()[2]))
            return fail(QObject::tr("ZipPack produced a non-finite vertex."));
    vcg::tri::UpdateBounding<VCGMesh>::Box(output);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(output);
    mask |= Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL;

    const int index = doc.addMesh(output, {}, mask);
    if (index < 0)
        return fail(QObject::tr("Could not add the zippered surface."));
    MeshScalars::nameCurrent(doc.mesh(index), MeshScalars::Element::Vertex, QStringLiteral("confidence"));
    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.newMeshIndices.push_back(index);
    result.outputValues.insert(QStringLiteral("sample_spacing"), spacing);
    result.outputValues.insert(QStringLiteral("scan_count"), scans.size());
    if (!closedWarning.isEmpty())
        result.infoMessages << closedWarning;
    return result;
}

void registerZipperingFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<ZipperingFilterPlugin>());
}
