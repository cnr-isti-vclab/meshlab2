#include "openGRfilterplugin.h"

#include "alignmentlayers.h"
#include "document.h"
#include "filterparam.h"
#include "meshfilterpluginmanager.h"
#include "vcgmesh.h"

// The order matters: OpenGR's functors use Traits4pcs and the kd-tree without including them.
#include <gr/algorithms/match4pcsBase.h>
#include <gr/accelerators/kdtree.h>
#include <gr/algorithms/Functor4pcs.h>
#include <gr/algorithms/FunctorSuper4pcs.h>
#include <gr/algorithms/PointPairFilter.h>
#include <gr/algorithms/match3pcs.h>
#include <gr/utils/logger.h>
#include <gr/utils/sampling.h>
#include <wrap/io_trimesh/io_mask.h>

#include <QElapsedTimer>
#include <QMatrix4x4>
#include <QObject>

#include <algorithm>
#include <vector>

namespace {

constexpr QLatin1StringView kAlignLayer("align_layer_to_reference_by_congruent_point_sets_opengr");
constexpr QLatin1StringView kAlignSets("align_sets_by_congruent_point_sets_opengr");

using Mask = vcg::tri::io::Mask;
using Scalar = double;
using GrPoint = gr::Point3D<Scalar>;

MeshFilterRunResult fail(const QString &message)
{
    MeshFilterRunResult result;
    result.errorMessage = message;
    return result;
}

// The layers' live vertices in the document's space: positions through each layer's matrix,
// normals through its inverse transpose, colors as 0-255 RGB. Whether every layer had normals,
// and colors, is reported, so that the checks on them are not run against zero vectors.
std::vector<GrPoint> documentPoints(const Document &doc, const std::vector<int> &layers, bool &normals, bool &colors)
{
    std::vector<GrPoint> points;
    for (const int layer : layers) {
        const Document::MeshEntry &entry = doc.mesh(layer);
        normals = normals && (entry.ioMask & Mask::IOM_VERTNORMAL);
        colors = colors && (entry.ioMask & Mask::IOM_VERTCOLOR);
        const QMatrix4x4 &m = entry.transform;
        const QMatrix3x3 n = m.normalMatrix();
        for (const VCGVertex &v : entry.mesh.vert) {
            if (v.IsD())
                continue;
            const QVector3D p = m.map(QVector3D(v.cP()[0], v.cP()[1], v.cP()[2]));
            GrPoint q(p.x(), p.y(), p.z());
            const QVector3D vn(v.cN()[0], v.cN()[1], v.cN()[2]);
            QVector3D tn(n(0, 0) * vn.x() + n(0, 1) * vn.y() + n(0, 2) * vn.z(),
                         n(1, 0) * vn.x() + n(1, 1) * vn.y() + n(1, 2) * vn.z(),
                         n(2, 0) * vn.x() + n(2, 1) * vn.y() + n(2, 2) * vn.z());
            tn.normalize();
            q.set_normal(GrPoint::VectorType(tn.x(), tn.y(), tn.z()));
            q.set_rgb(GrPoint::VectorType(v.cC()[0], v.cC()[1], v.cC()[2]));
            points.push_back(q);
        }
    }
    return points;
}

// Thrown from Progress when the user cancels: OpenGR has no way to stop a search, but it calls
// its visitor after every base, and unwinds cleanly (it holds only standard containers).
struct Canceled {};

// OpenGR's transform visitor, put to use as a progress report: after every base it gets the
// share of the search done (the larger of the trials' and the time limit's, so it moves in
// whole seconds on a long search), or -1 when a base improved on the best score, and that score.
// A cancel takes effect there, between bases, as the time limit does.
struct Progress {
    vcg::CallBackPos *cb = nullptr;
    template<typename Derived>
    void operator()(typename Derived::Scalar fraction, typename Derived::Scalar score, const Eigen::MatrixBase<Derived> &) const
    {
        if (cb && fraction >= 0
            && !(*cb)(int(100 * std::min<double>(fraction, 1)),
                      qPrintable(QObject::tr("Searching, best score %1").arg(double(score), 0, 'f', 3))))
            throw Canceled{};
    }
    constexpr bool needsGlobalTransformation() const { return false; }
};

// One matcher run: Matcher is a 4PCS matcher with its functor, or 3PCS. The options are copied
// field by field from `from`, since each matcher type has an options type of its own.
template<typename Matcher, typename Options>
Scalar match(const std::vector<GrPoint> &reference, const std::vector<GrPoint> &moving, const Options &from, Scalar overlap,
             Progress &progress, Eigen::Matrix<Scalar, 4, 4> &matrix)
{
    typename Matcher::OptionsType options;
    options.delta = from.delta;
    options.sample_size = from.sample_size;
    options.max_time_seconds = from.max_time_seconds;
    options.randomSeed = from.randomSeed;
    options.max_angle = from.max_angle;
    options.max_translation_distance = from.max_translation_distance;
    options.max_normal_difference = from.max_normal_difference;
    options.max_color_distance = from.max_color_distance;
    options.configureOverlap(overlap);
    gr::Utils::Logger logger(gr::Utils::NoLog);
    Matcher matcher(options, logger);
    gr::UniformDistSampler<GrPoint> sampler;
    return matcher.ComputeTransformation(reference, moving, matrix, sampler, progress);
}

// Super4PCS, 4PCS or 3PCS (the `method` parameter) of the moving layers onto the reference ones, all in the
// document's space; the matrix found is a correction, composed onto the moving layers' own.
MeshFilterRunResult align(const FilterParams &params, Document &doc, const std::vector<int> &moving,
                          const std::vector<int> &reference)
{
    bool normals = true, colors = true;
    const std::vector<GrPoint> movingPoints = documentPoints(doc, moving, normals, colors);
    const std::vector<GrPoint> referencePoints = documentPoints(doc, reference, normals, colors);
    if (movingPoints.size() < 4 || referencePoints.size() < 4)
        return fail(QObject::tr("Each side needs at least 4 points."));

    using Options = gr::Match4pcsBase<gr::FunctorSuper4PCS, GrPoint, gr::DummyTransformVisitor, gr::AdaptivePointFilter,
                                      gr::AdaptivePointFilter::Options>::OptionsType;
    Options options;
    options.delta = Scalar(params.getDouble(QStringLiteral("accuracy")));
    options.sample_size = size_t(std::max(4, params.getInt(QStringLiteral("samples"))));
    options.max_time_seconds = std::max(1, params.getInt(QStringLiteral("timeLimit")));
    options.randomSeed = params.getRandomSeed().value;
    const double rotation = params.getDouble(QStringLiteral("maximumRotation"));
    const double translation = params.getDouble(QStringLiteral("maximumTranslation"));
    options.max_angle = rotation > 0 ? Scalar(rotation * M_PI / 180) : Scalar(-1);
    options.max_translation_distance = translation > 0 ? Scalar(translation) : Scalar(-1);
    // A check on normals, or colors, only when every layer has them; the angle OpenGR takes in degrees.
    const double normalAngle = params.getDouble(QStringLiteral("maximumNormalAngle"));
    const double colorDistance = params.getDouble(QStringLiteral("maximumColorDifference"));
    options.max_normal_difference = normals && normalAngle < 180 ? Scalar(normalAngle) : Scalar(-1);
    options.max_color_distance = colors && colorDistance > 0 ? Scalar(colorDistance) : Scalar(-1);
    if (!options.configureOverlap(Scalar(params.getDouble(QStringLiteral("overlap")))))
        return fail(QObject::tr("The overlap must be between 0 and 1."));
    if (!(options.delta > 0))
        return fail(QObject::tr("The accuracy must be positive."));

    const Scalar overlap = Scalar(params.getDouble(QStringLiteral("overlap")));
    const QString method = params.getEnum(QStringLiteral("method"));
    const QString methodName = method == QStringLiteral("3pcs") ? QStringLiteral("3PCS")
                             : method == QStringLiteral("4pcs") ? QStringLiteral("4PCS") : QStringLiteral("Super4PCS");
    Eigen::Matrix<Scalar, 4, 4> matrix = Eigen::Matrix<Scalar, 4, 4>::Identity();
    QElapsedTimer timer;
    timer.start();
    Scalar score = 0;
    try {
        // The reference is OpenGR's P, whose bases are sought in Q: the matrix moves Q onto P.
        using Filter = gr::AdaptivePointFilter;
        using Visitor = Progress;
        Progress progress{ doc.progressCallback() };
        if (method == QStringLiteral("3pcs"))
            score = match<gr::Match3pcs<GrPoint, Visitor, Filter, Filter::Options>>(referencePoints, movingPoints, options, overlap, progress, matrix);
        else if (method == QStringLiteral("4pcs"))
            score = match<gr::Match4pcsBase<gr::Functor4PCS, GrPoint, Visitor, Filter, Filter::Options>>(
                referencePoints, movingPoints, options, overlap, progress, matrix);
        else
            score = match<gr::Match4pcsBase<gr::FunctorSuper4PCS, GrPoint, Visitor, Filter, Filter::Options>>(
                referencePoints, movingPoints, options, overlap, progress, matrix);
    } catch (const Canceled &) {
        return fail(QObject::tr("Operation canceled."));
    } catch (const std::exception &e) {
        return fail(QObject::tr("OpenGR failed: %1").arg(QString::fromLocal8Bit(e.what())));
    }
    const double seconds = timer.elapsed() / 1000.0;

    QMatrix4x4 correction;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            correction(r, c) = float(matrix(r, c));
    for (const int layer : moving)
        doc.setMeshTransform(layer, correction * doc.mesh(layer).transform);

    const auto label = [&doc](const std::vector<int> &layers) {
        if (layers.size() > 3)
            return QObject::tr("%1 layers").arg(layers.size());
        QStringList names;
        for (const int layer : layers)
            names << doc.mesh(layer).name;
        return names.join(QStringLiteral(", "));
    };
    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.infoMessages
        << QObject::tr("Moved '%1' onto '%2' by %3.").arg(label(moving), label(reference), methodName)
        << QObject::tr("Score: %1 (the share of the reference's %2 samples that the moved layers come within the "
                       "accuracy of: OpenGR's largest common pointset).").arg(score, 0, 'f', 4).arg(options.sample_size)
        << QObject::tr("Searched for %1 s of the %2 s allowed%3.").arg(seconds, 0, 'f', 1).arg(options.max_time_seconds)
               .arg(seconds >= options.max_time_seconds - 0.5
                        ? QObject::tr(": the time limit ended the search, so the result depends on the machine's speed")
                        : QString());
    if (method == QStringLiteral("3pcs"))
        result.infoMessages << QObject::tr("3PCS checks neither normals nor colors.");
    else if (!normals)
        result.infoMessages << QObject::tr("A layer has no normals: the normal check was not used.");
    result.outputValues["score"] = double(score);
    result.outputValues["seconds"] = seconds;
    return result;
}

} // namespace

QString OpenGRFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.opengr");
}

QString OpenGRFilterPlugin::name() const
{
    return QObject::tr("OpenGR Filters");
}

MeshFilterRunResult OpenGRFilterPlugin::runFilter(const QString &filterId, const FilterParams &params, Document &doc) const
{
    std::vector<int> moving, reference;
    QString error;
    if (filterId == QString::fromLatin1(kAlignLayer)) {
        const int current = doc.currentMeshIndex();
        if (current < 0 || current >= doc.meshCount())
            return fail(QObject::tr("Registration requires a valid current layer."));
        moving = { current };
        if (!AlignmentLayers::reference(params, doc, moving, true, reference, error))
            return fail(error);
        return align(params, doc, moving, reference);
    }
    if (filterId == QString::fromLatin1(kAlignSets)) {
        if (!AlignmentLayers::sets(params, doc, moving, reference, error))
            return fail(error);
        MeshFilterRunResult result = align(params, doc, moving, reference);
        if (result.success) {
            MeshFilterVisibilitySet joined; // both sets, now placed relative to each other, as Open3D's do
            joined.name = QStringLiteral("aligned");
            for (const int layer : reference)
                joined.meshIndices.push_back(layer);
            for (const int layer : moving)
                joined.meshIndices.push_back(layer);
            result.visibilitySets.push_back(joined);
        }
        return result;
    }
    return fail(QObject::tr("Unknown filter id: %1").arg(filterId));
}

void registerOpenGRFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<OpenGRFilterPlugin>());
}
