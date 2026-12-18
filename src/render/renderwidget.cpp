#include "renderwidget.h"

#include "rendersettingsjson.h"

#include "preferences.h"
#include "colormap.h"
#include "document.h"
#include "interactivetool.h"
#include "meshscalars.h"
#include "toolstrip.h"
#include "qualityrange.h"
#include "clipplane.h"
#include "renderoverlaypanel.h"
#include "viewaxisgizmo.h"
#include "environmentmap.h"
#include "lightgizmo.h"
#include "viewgridlayout.h"
#include <wrap/io_trimesh/io_mask.h>
#include <vcg/complex/algorithms/clean.h>
#include <vcg/complex/algorithms/update/topology.h>
#include <vcg/complex/algorithms/update/flag.h>
#include <vcg/simplex/face/topology.h>
#include <QApplication>
#include <QSurfaceFormat>
#include <QEventLoop>
#include <QScopeGuard>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLabel>
#include <QListWidget>
#include <QFontMetrics>
#include <QPainter>
#include <QRadialGradient>
#include <QLinearGradient>
#include <QPaintEvent>
#include <QPixmap>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QTimer>
#include <QtMath>
#include <QWheelEvent>
#include <QVector3D>
#include <QVector4D>
#include <algorithm>
#include <cstring>
#include <exception>
#include <cmath>
#include <limits>
#include <utility>

namespace {

// Moved to MeshLab2Core so they can be unit tested; see rendersettingsjson.h.
using RenderSettingsJson::fuzzyFloatEqual;
using RenderSettingsJson::parseFloatValue;
using RenderSettingsJson::colorToJsonArray;
using RenderSettingsJson::parseColorArray;
using RenderSettingsJson::enumToInt;
using RenderSettingsJson::parseEnumInt;

class InteractiveToolOverlay final : public QWidget
{
public:
    explicit InteractiveToolOverlay(RenderWidget *view)
        : QWidget(view), m_view(view)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAutoFillBackground(false);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        InteractiveTool *tool = m_view ? m_view->activeTool() : nullptr;
        const RenderWidget::ViewMode mode = m_view ? m_view->viewMode() : RenderWidget::ViewMode::Scene3D;
        if (!tool || !(mode == RenderWidget::ViewMode::Scene3D
                       || (mode == RenderWidget::ViewMode::RasterImage && tool->supportsRasterView())))
            return;
        QPainter painter(this);
        tool->paintOverlay(painter);
    }

private:
    RenderWidget *m_view = nullptr;
};


// A history state shown over the view while its dot or thumbnail is hovered in the Action
// History: its snapshot, filling the view, inside a cloudy frame and under a Preview label,
// so it reads as a glimpse of another state and not as the document. It takes no input and
// the live scene underneath is untouched; hiding it is all it takes to get the view back.
class StatePreviewOverlay final : public QWidget
{
public:
    explicit StatePreviewOverlay(QWidget *parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }

    void setPreview(const QPixmap &snapshot, const QString &label)
    {
        m_snapshot = snapshot;
        m_label = label;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        // Filling the view; what the crop takes off the edges is under the frame anyway.
        const QSize fitted = m_snapshot.deviceIndependentSize().toSize().scaled(
            size(), Qt::KeepAspectRatioByExpanding);
        p.drawPixmap(QRect(QPoint((width() - fitted.width()) / 2, (height() - fitted.height()) / 2),
                           fitted),
                     m_snapshot);

        // The frame: milky fog fading inward from every edge, with puffs along it so it reads
        // as cloud rather than as a vignette. The puffs vary by a fixed pattern, so the frame
        // stays put as it repaints. Their size and spacing follow the band, kept narrow so the
        // frame takes little of the snapshot.
        const int band = std::max(14, std::min(width(), height()) / 18);
        const QColor fog(240, 242, 246, 235);
        const QColor clear(240, 242, 246, 0);
        const auto fade = [&](const QRect &r, QPointF from, QPointF to) {
            QLinearGradient g(from, to);
            g.setColorAt(0.0, fog);
            g.setColorAt(1.0, clear);
            p.fillRect(r, g);
        };
        fade(QRect(0, 0, width(), band), QPointF(0, 0), QPointF(0, band));
        fade(QRect(0, height() - band, width(), band), QPointF(0, height()), QPointF(0, height() - band));
        fade(QRect(0, 0, band, height()), QPointF(0, 0), QPointF(band, 0));
        fade(QRect(width() - band, 0, band, height()), QPointF(width(), 0), QPointF(width() - band, 0));
        const auto puff = [&](QPointF centre, qreal radius) {
            QRadialGradient g(centre, radius);
            g.setColorAt(0.0, fog);
            g.setColorAt(1.0, clear);
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawEllipse(centre, radius, radius);
        };
        static constexpr qreal kPuffSizes[] = {1.0, 0.75, 1.2, 0.85, 1.05, 0.7, 1.15, 0.9};
        const qreal step = band * 1.1;
        int k = 0;
        for (qreal x = 0; x <= width(); x += step, ++k) {
            puff(QPointF(x, 0), band * kPuffSizes[k % 8]);
            puff(QPointF(x, height()), band * kPuffSizes[(k + 3) % 8]);
        }
        for (qreal y = step; y < height(); y += step, ++k) {
            puff(QPointF(0, y), band * kPuffSizes[k % 8]);
            puff(QPointF(width(), y), band * kPuffSizes[(k + 5) % 8]);
        }

        // And a label that says what this is, over the top of the frame.
        QFont font = p.font();
        font.setBold(true);
        p.setFont(font);
        const QFontMetrics fm(font);
        const QString text = m_label.isEmpty() ? QObject::tr("Preview")
                                               : QObject::tr("Preview \u00B7 %1").arg(m_label);
        // Rounded up from the fractional advance, which is what eliding measures against.
        const int textW = std::min(int(std::ceil(QFontMetricsF(font).horizontalAdvance(text))),
                                   std::max(0, width() - 2 * band));
        const QRect pill(QPoint((width() - textW) / 2 - 12, band / 3),
                         QSize(textW + 24, fm.height() + 10));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(28, 30, 36, 220));
        p.drawRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
        p.setPen(QColor(246, 246, 250));
        p.drawText(pill, Qt::AlignCenter, fm.elidedText(text, Qt::ElideRight, textW));
    }

private:
    QPixmap m_snapshot;
    QString m_label;
};

bool fuzzyVec3Equal(const QVector3D &a, const QVector3D &b, float eps = 1e-6f)
{
    return fuzzyFloatEqual(a.x(), b.x(), eps)
        && fuzzyFloatEqual(a.y(), b.y(), eps)
        && fuzzyFloatEqual(a.z(), b.z(), eps);
}

bool fuzzyQuatEqual(const QQuaternion &a, const QQuaternion &b, float eps = 1e-6f)
{
    return fuzzyFloatEqual(a.x(), b.x(), eps)
        && fuzzyFloatEqual(a.y(), b.y(), eps)
        && fuzzyFloatEqual(a.z(), b.z(), eps)
        && fuzzyFloatEqual(a.scalar(), b.scalar(), eps);
}

bool fuzzyStateEqual(const ViewTrackball::State &a, const ViewTrackball::State &b)
{
    return fuzzyVec3Equal(a.center, b.center)
        && fuzzyQuatEqual(a.rotation, b.rotation)
        && fuzzyFloatEqual(a.distance, b.distance)
        && fuzzyFloatEqual(a.radius, b.radius)
        && fuzzyFloatEqual(a.fovYDeg, b.fovYDeg)
        && a.projection == b.projection
        && fuzzyFloatEqual(a.nearClipRatio, b.nearClipRatio)
        && fuzzyFloatEqual(a.gizmoBaseRadius, b.gizmoBaseRadius)
        && fuzzyFloatEqual(a.gizmoReferenceDistance, b.gizmoReferenceDistance)
        && fuzzyFloatEqual(a.gizmoReferenceFovYDeg, b.gizmoReferenceFovYDeg);
}

QString quickHelpOverlayHtml()
{
    static QString cached;
    if (!cached.isEmpty())
        return cached;

    QFile file(QStringLiteral(":/resources/quick_help_overlay.html"));
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        cached = QString::fromUtf8(file.readAll());
        // The camera keys read differently by platform, so the page names them by placeholders.
        cached.replace(QStringLiteral("%RESET_CAMERA_SHORTCUT%"),
                       RenderWidget::resetCameraShortcut().toString(QKeySequence::NativeText)
                           .toHtmlEscaped());
        cached.replace(QStringLiteral("%FRAME_SCENE_FROM_EYE_SHORTCUT%"),
                       RenderWidget::frameSceneFromEyeShortcut().toString(QKeySequence::NativeText)
                           .toHtmlEscaped());
    }

    if (cached.isEmpty()) {
        cached = QStringLiteral(
            "<div style='font-size:11px; line-height:1.35;'>"
            "<div style='font-size:14px; font-weight:600; margin-bottom:6px;'>Quick Help</div>"
            "<div>Quick help resource could not be loaded.</div>"
            "</div>");
    }

    return cached;
}

bool hasQuality(const Document::MeshEntry &entry, QualityElement element)
{
    using Mask = vcg::tri::io::Mask;
    const int bit = element == QualityElement::Vertex ? Mask::IOM_VERTQUALITY
                  : element == QualityElement::Face   ? Mask::IOM_FACEQUALITY
                  : element == QualityElement::Edge   ? Mask::IOM_EDGEQUALITY
                                                      : 0;
    return (entry.ioMask & bit) != 0;
}

// Which scalar the histogram shows for a mesh. Auto prefers the per-vertex one, then the
// per-face, then the per-edge one, which a polyline may carry alone.
QualityElement histogramQualityElement(const Document::MeshEntry &entry, QualityHistogramSource source)
{
    const auto ifPresent = [&entry](QualityElement e) {
        return hasQuality(entry, e) ? e : QualityElement::None;
    };
    switch (source) {
    case QualityHistogramSource::Auto:
        for (QualityElement e : { QualityElement::Vertex, QualityElement::Face, QualityElement::Edge })
            if (hasQuality(entry, e))
                return e;
        return QualityElement::None;
    case QualityHistogramSource::VertexQuality:
        return ifPresent(QualityElement::Vertex);
    case QualityHistogramSource::FaceQuality:
        return ifPresent(QualityElement::Face);
    case QualityHistogramSource::EdgeQuality:
        return ifPresent(QualityElement::Edge);
    }
    return QualityElement::None;
}

// The name of the scalar `element` stands for: the current one of that element.
QString qualityScalarName(const Document::MeshEntry &entry, QualityElement element)
{
    switch (element) {
    case QualityElement::Vertex: return MeshScalars::currentName(entry, MeshScalars::Element::Vertex);
    case QualityElement::Face: return MeshScalars::currentName(entry, MeshScalars::Element::Face);
    case QualityElement::Edge: return MeshScalars::currentName(entry, MeshScalars::Element::Edge);
    case QualityElement::None: break;
    }
    return {};
}

// The finite and non-finite values of one scalar, of the live elements; the range and the
// histogram both drop the non-finite ones themselves.
std::vector<float> qualityValues(const VCGMesh &mesh, QualityElement element)
{
    std::vector<float> values;
    const auto collect = [&values](const auto &container) {
        values.reserve(container.size());
        for (const auto &el : container)
            if (!el.IsD())
                values.push_back(float(el.cQ()));
    };
    if (element == QualityElement::Vertex)
        collect(mesh.vert);
    else if (element == QualityElement::Face)
        collect(mesh.face);
    else if (element == QualityElement::Edge)
        collect(mesh.edge);
    return values;
}

QString qualityBakeFilterEnumColorMap(const QString &mapId)
{
    const QString id = mapId.trimmed().toLower();
    static const QStringList knownIds = {
        QStringLiteral("rgb"),
        QStringLiteral("rainbow"),
        QStringLiteral("gray"),
        QStringLiteral("viridis"),
        QStringLiteral("plasma"),
        QStringLiteral("cividis"),
        QStringLiteral("turbo"),
        QStringLiteral("rdpu"),
        QStringLiteral("constant")
    };
    return knownIds.contains(id) ? id : QStringLiteral("rainbow");
}


bool parseVec3Value(const QJsonValue &value, QVector3D &outValue)
{
    if (!value.isArray())
        return false;
    const QJsonArray arr = value.toArray();
    if (arr.size() != 3)
        return false;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    if (!parseFloatValue(arr[0], x) || !parseFloatValue(arr[1], y) || !parseFloatValue(arr[2], z))
        return false;
    outValue = QVector3D(x, y, z);
    return true;
}

bool parseQuatXyzwValue(const QJsonValue &value, QQuaternion &outValue)
{
    if (!value.isArray())
        return false;
    const QJsonArray arr = value.toArray();
    if (arr.size() != 4)
        return false;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
    if (!parseFloatValue(arr[0], x)
        || !parseFloatValue(arr[1], y)
        || !parseFloatValue(arr[2], z)
        || !parseFloatValue(arr[3], w)) {
        return false;
    }
    outValue = QQuaternion(w, x, y, z);
    return true;
}


QString viewModeToJson(RenderWidget::ViewMode mode)
{
    switch (mode) {
    case RenderWidget::ViewMode::Scene3D:
        return QStringLiteral("Scene3D");
    case RenderWidget::ViewMode::ParametrizationUV:
        return QStringLiteral("ParametrizationUV");
    case RenderWidget::ViewMode::RasterImage:
        return QStringLiteral("RasterImage");
    }
    return QStringLiteral("Scene3D");
}

bool parseViewMode(const QJsonValue &value, RenderWidget::ViewMode &outMode)
{
    if (!value.isString())
        return false;
    const QString s = value.toString();
    if (s == QStringLiteral("Scene3D")) {
        outMode = RenderWidget::ViewMode::Scene3D;
        return true;
    }
    if (s == QStringLiteral("ParametrizationUV")) {
        outMode = RenderWidget::ViewMode::ParametrizationUV;
        return true;
    }
    if (s == QStringLiteral("RasterImage")) {
        outMode = RenderWidget::ViewMode::RasterImage;
        return true;
    }
    return false;
}

QString layerKindToJson(CurrentLayerKind kind)
{
    switch (kind) {
    case CurrentLayerKind::Mesh:
        return QStringLiteral("Mesh");
    case CurrentLayerKind::Raster:
        return QStringLiteral("Raster");
    case CurrentLayerKind::None:
        return QStringLiteral("None");
    }
    return QStringLiteral("None");
}

bool parseLayerKind(const QJsonValue &value, CurrentLayerKind &outKind)
{
    if (!value.isString())
        return false;
    const QString s = value.toString();
    if (s == QStringLiteral("Mesh")) {
        outKind = CurrentLayerKind::Mesh;
        return true;
    }
    if (s == QStringLiteral("Raster")) {
        outKind = CurrentLayerKind::Raster;
        return true;
    }
    if (s == QStringLiteral("None")) {
        outKind = CurrentLayerKind::None;
        return true;
    }
    return false;
}

bool parseTrackballStateObject(const QJsonObject &obj, ViewTrackball::State &outState, QString *error)
{
    // Single source of truth lives in MeshLab2Core so filters can share it.
    return ViewTrackball::stateFromJson(obj, outState, error);
}


double niceTickStep(double roughStep)
{
    if (!std::isfinite(roughStep) || roughStep <= 0.0)
        return 0.0;
    const double exponent = std::floor(std::log10(roughStep));
    const double base = std::pow(10.0, exponent);
    const double fraction = roughStep / base;
    double niceFraction = 1.0;
    if (fraction < 1.5) {
        niceFraction = 1.0;
    } else if (fraction < 2.25) {
        niceFraction = 2.0;
    } else if (fraction < 3.75) {
        niceFraction = 2.5;
    } else if (fraction < 7.5) {
        niceFraction = 5.0;
    } else {
        niceFraction = 10.0;
    }
    return niceFraction * base;
}

struct NiceTickValues {
    std::vector<double> values;
    double step = 0.0;
};

NiceTickValues buildNiceTickValues(double minValue, double maxValue, int targetCount)
{
    NiceTickValues out;
    if (!std::isfinite(minValue) || !std::isfinite(maxValue))
        return out;
    if (targetCount < 2)
        targetCount = 2;
    if (maxValue < minValue)
        std::swap(minValue, maxValue);

    const double range = maxValue - minValue;
    if (!(range > 0.0)) {
        out.values = {minValue, maxValue};
        return out;
    }

    const double roughStep = range / double(std::max(1, targetCount - 1));
    const double step = niceTickStep(roughStep);
    out.step = (step > 0.0) ? step : roughStep;

    std::vector<double> interior;
    const double eps = range * 1e-9 + 1e-12;
    if (out.step > 0.0) {
        double v = std::ceil((minValue + eps) / out.step) * out.step;
        for (; v < maxValue - eps; v += out.step) {
            interior.push_back(v);
            if (interior.size() > 4096)
                break;
        }
    }

    out.values.reserve(64);
    out.values.push_back(minValue);
    if (!interior.empty())
        out.values.insert(out.values.end(), interior.begin(), interior.end());
    out.values.push_back(maxValue);
    return out;
}

int decimalsForStep(double step)
{
    if (!std::isfinite(step) || step <= 0.0)
        return 3;
    step = std::abs(step);
    for (int decimals = 0; decimals <= 5; ++decimals) {
        const double scaled = step * std::pow(10.0, decimals);
        if (std::abs(scaled - std::round(scaled)) < 1e-6)
            return decimals;
    }
    return 4;
}
}

namespace {

// Seed the per-view defaults from the application preferences. Only the initial value comes
// from here: once a view exists the user drives it from the overlay panel, and the
// render-state JSON carries whatever they chose.
RenderSettings preferenceRenderSettings()
{
    RenderSettings settings;
    settings.qualityHistogramColorMapId =
        Preferences::instance().stringValue(QStringLiteral("scalar.defaultColorMap"));
    settings.qualityHistogramBins =
        Preferences::instance().intValue(QStringLiteral("scalar.histogramBins"));
    settings.referenceGrid = defaultReferenceGrid();
    return settings;
}

// The projection a new view starts in; after that the view owns it (the menu, Shift+wheel
// and the camera JSON change it, and Reset Camera leaves it alone).
Projection preferenceProjection()
{
    return Preferences::instance().stringValue(QStringLiteral("view.projection"))
               == ViewTrackball::projectionJsonName(Projection::Orthographic)
        ? Projection::Orthographic
        : Projection::Perspective;
}

} // namespace

QKeySequence RenderWidget::resetCameraShortcut()
{
#ifdef Q_OS_MACOS
    return QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H);
#else
    return QKeySequence(Qt::CTRL | Qt::Key_H);
#endif
}

QKeySequence RenderWidget::frameSceneFromEyeShortcut()
{
    return QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F);
}

RenderWidget::RenderWidget(Document *doc, QWidget *parent)
    : QRhiWidget(parent), m_doc(doc)
{
    // MESHLAB2_GRAPHICS_API picks the graphics API instead of the platform's default (Metal on
    // macOS, Direct3D 11 on Windows, OpenGL elsewhere): opengl, vulkan, metal, d3d11 or d3d12. It
    // is for trying a problem on another platform's API -- OpenGL on a Mac fails as Linux does --
    // and for asking a tester to try another one. Every view reads it, so a window never mixes two.
    const QByteArray requestedApi = qgetenv("MESHLAB2_GRAPHICS_API").toLower();
    const std::pair<const char *, QRhiWidget::Api> apis[] = {
        { "opengl", Api::OpenGL }, { "vulkan", Api::Vulkan }, { "metal", Api::Metal },
        { "d3d11", Api::Direct3D11 }, { "d3d12", Api::Direct3D12 },
    };
    for (const auto &[name, api] : apis) {
        if (requestedApi == name)
            setApi(api);
    }
    // Asked for, OpenGL gets a core profile: the shaders are GLSL 150, which the 2.1 context a
    // Mac gives by default cannot run, and which a Linux driver's default context runs as this.
    if (requestedApi == "opengl" && QSurfaceFormat::defaultFormat().profile() != QSurfaceFormat::CoreProfile) {
        QSurfaceFormat format = QSurfaceFormat::defaultFormat();
        format.setVersion(3, 3);
        format.setProfile(QSurfaceFormat::CoreProfile);
        QSurfaceFormat::setDefaultFormat(format);
    }
    m_renderSettings = preferenceRenderSettings();
    m_trackball.setProjection(preferenceProjection());
    // The grid's look is read from the preferences every frame; this is what makes a change in the
    // dialog show without waiting for something else to repaint.
    connect(&Preferences::instance(), &Preferences::changed, this,
            [this](const QString &id, const QVariant &value) {
        // The near plane sets depth precision, so a change has to show in the open views: it is
        // the value you tune while looking at the flicker it is meant to cure.
        if (id == QLatin1String("view.nearClipRatio")) {
            m_trackball.setNearClipRatio(float(value.toDouble()));
            update();
        } else if (id.startsWith(QLatin1String("view.grid.")) || id == QLatin1String("render.pointPrimitive")) {
            update();
        }
    });

    setFocusPolicy(Qt::StrongFocus); // receive key events for interactive tools
    setMouseTracking(true); // interactive tools need button-free hover feedback
    m_currentViewIndicator = new QWidget(this);
    m_currentViewIndicator->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_currentViewIndicator->setStyleSheet(QStringLiteral(
        "QWidget {"
        "  background: transparent;"
        "  border: 1px solid rgba(0,174,255,240);"
        "  border-radius: 4px;"
        "}"));
    m_currentViewIndicator->hide();

    m_toolOverlayWidget = new InteractiveToolOverlay(this);
    m_toolOverlayWidget->setGeometry(rect());

    createOverlayButtons();
    m_uvTextureGroupList = new QListWidget(this);
    m_uvTextureGroupList->setViewMode(QListView::IconMode);
    m_uvTextureGroupList->setFlow(QListView::LeftToRight);
    m_uvTextureGroupList->setWrapping(false);
    m_uvTextureGroupList->setMovement(QListView::Static);
    m_uvTextureGroupList->setIconSize(QSize(64, 64));
    m_uvTextureGroupList->setFixedHeight(88);
    m_uvTextureGroupList->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_uvTextureGroupList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_uvTextureGroupList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_uvTextureGroupList->hide();
    connect(m_uvTextureGroupList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const int meshIndex = m_doc ? m_doc->currentMeshIndex() : -1;
        if (!item || !m_doc || meshIndex < 0 || meshIndex >= m_doc->meshCount())
            return;
        m_uvTextureGroupByMesh[m_doc->mesh(meshIndex).meshId] = item->data(Qt::UserRole).toInt();
        update();
    });
    ensureVisibilitySize();
    syncPerMeshRenderModesWithDocument();
    syncOverlaySettingsToCurrentMesh();
    refreshColorSourceAvailability();

    connect(m_doc, &Document::bulkLoadFinished, this, [this] { update(); });
    // A tool that labels lengths with the unit has to show the new one.
    connect(m_doc, &Document::unitChanged, this, [this] { update(); });
    connect(m_doc, &Document::meshAdded, this, [this](int index) {
        // An undo restore announces every layer; undoRestoreCompleted handles them at once.
        if (m_doc->isRestoringUndoRedo())
            return;
        if (index >= 0 && index <= int(m_meshVisibility.size()))
            m_meshVisibility.insert(m_meshVisibility.begin() + index, true);
        else
            ensureVisibilitySize();
        // Reframing exists so that what you just added is visible, which is why the
        // default only reframes when the addition would land off-screen: framing on every
        // add threw away a camera the user had set, and not framing at all can drop a mesh
        // outside the view with no sign it loaded. The first mesh into an empty document
        // always frames, whatever the setting -- the alternative is a view pointed at
        // nothing. See view.reframeOnMeshAdded in resources/preferences.json.
        {
            const QString mode =
                Preferences::instance().stringValue(QStringLiteral("view.reframeOnMeshAdded"));
            const bool firstMesh = m_doc->meshCount() <= 1;
            if (mode == QLatin1String("never"))
                m_reframeCameraRequested = m_reframeCameraRequested || firstMesh;
            else if (mode == QLatin1String("always") || firstMesh
                     || !meshFitsInCurrentFrame(index))
                m_reframeCameraRequested = true;
        }
        onLayersChanged(true);
    });
    // After an undo the view shows what the document shows, layer for layer.
    connect(m_doc, &Document::undoRestoreCompleted, this, [this] {
        ensureVisibilitySize();
        for (int i = 0; i < m_doc->meshCount(); ++i)
            m_meshVisibility[size_t(i)] = m_doc->mesh(i).visible;
        onLayersChanged(true);
    });
    connect(m_doc, &Document::meshMoved, this, [this](int from, int to) {
        // The same layer, somewhere else in the list: its visibility moves with it, and a pick
        // in flight named a position that now holds another layer.
        invalidateToolPick();
        if (m_activeTool) {
            m_activeTool->cancelGesture();
            updateToolStrip();
        }
        ensureVisibilitySize();
        if (from >= 0 && from < int(m_meshVisibility.size()) && to >= 0
            && to < int(m_meshVisibility.size())) {
            const bool visible = m_meshVisibility[size_t(from)];
            m_meshVisibility.erase(m_meshVisibility.begin() + from);
            m_meshVisibility.insert(m_meshVisibility.begin() + to, visible);
        }
        updateBoundingBoxCornersOverlay();
        update();
    });
    connect(m_doc, &Document::meshRemoved, this, [this](int index) {
        if (index >= 0 && index < int(m_meshVisibility.size()))
            m_meshVisibility.erase(m_meshVisibility.begin() + index);
        else
            ensureVisibilitySize();
        // Deliberately no reframe here. Deleting a layer is not a reason to move the
        // camera, and the next mesh into the emptied document frames it again anyway.
        onLayersChanged(true);
    });
    connect(m_doc, &Document::currentMeshChanged, this, [this](int) {
        syncPerMeshRenderModesWithDocument();
        syncOverlaySettingsToCurrentMesh();
        refreshColorSourceAvailability();
        m_uvFitRequested = true;
        updateQualityHistogramOverlay();
        // Which tile is marked as current, and which caption is highlighted, both move.
        layoutOverlayButtons();
        update();
    });
    connect(m_doc, &Document::currentLayerChanged, this, [this](CurrentLayerKind, int) {
        update();
    });
    // Renaming a layer arrives here too, and its tile caption is its name.
    connect(m_doc, &Document::meshDataChanged, this, [this](int) { onLayersChanged(false); });
    // Selection-only change: the selection overlay buffer rebuilds on its own
    // (keyed on selectionRevision), so just repaint — none of the heavy
    // meshDataChanged work (texture/UV cache, histogram) applies to selection.
    connect(m_doc, &Document::meshSelectionChanged, this, [this](int) {
        update();
    });
    connect(m_doc, &Document::rasterAdded, this, [this](int) {
        syncRasterCacheWithDocument();
        update();
    });
    connect(m_doc, &Document::rasterMoved, this, [this](int, int) {
        // Rasters are looked up by id and by the current index, which Document keeps on the same
        // raster; nothing here is positional, but what is drawn may be the current raster's.
        syncRasterCacheWithDocument();
        update();
    });
    connect(m_doc, &Document::rasterRemoved, this, [this](int) {
        syncRasterCacheWithDocument();
        update();
    });
    connect(m_doc, &Document::rasterVisibilityChanged, this, [this](int, bool) {
        update();
    });
    connect(m_doc, &Document::currentRasterChanged, this, [this](int index) {
        // Exit RasterImage mode if the active raster was removed and there is
        // no valid replacement. Selecting a mesh does NOT exit this mode.
        if (m_viewMode == ViewMode::RasterImage && index < 0) {
            m_viewMode = ViewMode::Scene3D;
            if (m_overlayPanel)
                m_overlayPanel->setViewerModeUv(false);
            updateBoundingBoxCornersOverlay();
        }
        update();
    });
    connect(m_doc, &Document::rasterDataChanged, this, [this](int) {
        syncRasterCacheWithDocument();
        update();
    });

    if (m_currentViewIndicator)
        m_currentViewIndicator->setGeometry(rect().adjusted(1, 1, -1, -1));
}

void RenderWidget::onLayersChanged(bool refitUv)
{
    invalidateToolPick();
    if (m_activeTool) {
        m_activeTool->cancelGesture();
        updateToolStrip();
    }
    syncPerMeshRenderModesWithDocument();
    syncOverlaySettingsToCurrentMesh();
    refreshColorSourceAvailability();
    m_textureSrbs.clear();
    syncUvCacheWithDocument();
    if (refitUv)
        m_uvFitRequested = true;
    m_qualityHistogram.valid = false;
    updateBoundingBoxCornersOverlay();
    updateQualityHistogramOverlay();
    layoutOverlayButtons();
    update();
}

void RenderWidget::ensureVisibilitySize()
{
    const int targetSize = m_doc ? m_doc->meshCount() : 0;
    if (targetSize <= 0) {
        m_meshVisibility.clear();
        return;
    }
    if (int(m_meshVisibility.size()) < targetSize)
        m_meshVisibility.resize(size_t(targetSize), true);
    else if (int(m_meshVisibility.size()) > targetSize)
        m_meshVisibility.resize(size_t(targetSize));
}

void RenderWidget::setRenderSettings(const RenderSettings &settings)
{
    const RenderSettings prev = m_renderSettings;
    m_renderSettings = settings;
    if (prev.layerArrangement != m_renderSettings.layerArrangement) {
        // The grid suspends any active tool, so its badge and cursor have to follow.
        updateToolStrip();
        applyToolCursor();
    }
    syncOverlaySettingsToCurrentMesh();
    if (m_overlayPanel)
        m_overlayPanel->setGlobalSettings(m_renderSettings);
    updateBoundingBoxCornersOverlay();
    updateQualityHistogramOverlay();
    layoutOverlayButtons();
    update();
}

bool RenderWidget::meshVisible(int index) const
{
    if (index < 0 || index >= int(m_meshVisibility.size()))
        return true;
    return m_meshVisibility[size_t(index)];
}

void RenderWidget::setMeshVisible(int index, bool visible)
{
    ensureVisibilitySize();
    if (index < 0 || index >= int(m_meshVisibility.size()))
        return;
    const size_t idx = size_t(index);
    if (m_meshVisibility[idx] == visible)
        return;
    m_meshVisibility[idx] = visible;
    updateBoundingBoxCornersOverlay();
    layoutOverlayButtons();
    update();
}

void RenderWidget::setMeshVisibilityState(const std::vector<bool> &visibility)
{
    ensureVisibilitySize();
    const size_t n = m_meshVisibility.size();
    bool changed = false;
    for (size_t i = 0; i < n; ++i) {
        const bool v = (i < visibility.size()) ? visibility[i] : true;
        if (m_meshVisibility[i] != v) {
            m_meshVisibility[i] = v;
            changed = true;
        }
    }
    if (!changed)
        return;
    updateBoundingBoxCornersOverlay();
    layoutOverlayButtons();
    update();
}

namespace {

// Half the width of the line framing each tile, as a fraction of the shorter side of what
// is being drawn -- tiles are inset on every side, so the line between two of them is twice
// this. Proportional to the image rather than to the widget, because the widget's size is
// not a reliable guide: a headless render context hosts a RenderWidget at its own default
// size and renders through a fixed-size buffer several times larger, and it shows() that
// widget, so neither the size nor the visibility distinguishes it from a real view.
//
// The line doubles as the margin that absorbs the few pixels a wide line or a large point
// can spill past the edge of its viewport into the tile next door.
constexpr double kViewTileFrameFraction = 0.0012;
constexpr int kViewTileFrameMinPx = 2;
constexpr int kViewTileFrameMaxPx = 8;

int viewTileFrameInset(const QSize &viewportSize)
{
    const int shorterSide = qMin(viewportSize.width(), viewportSize.height());
    return std::clamp(
        qRound(kViewTileFrameFraction * double(shorterSide)),
        kViewTileFrameMinPx,
        kViewTileFrameMaxPx);
}

} // namespace

bool RenderWidget::wantsQualityHistogramPanel() const
{
    if (!m_renderSettings.showQualityHistogram || m_viewMode != ViewMode::Scene3D || !m_doc)
        return false;
    const int meshIndex = m_doc->currentMeshIndex();
    return meshIndex >= 0 && meshIndex < m_doc->meshCount();
}

bool RenderWidget::wantsCurrentMeshOutline() const
{
    if (!m_renderSettings.highlightCurrentMesh || !m_doc || m_doc->meshCount() < 2
        || m_renderSettings.layerArrangement == LayerArrangement::Grid)
        return false;
    const int meshIndex = m_doc->currentMeshIndex();
    return meshIndex >= 0 && meshIndex < m_doc->meshCount();
}

int RenderWidget::qualityHistogramPanelWidth() const
{
    // A fraction of the view, clamped to a fixed pixel range rather than left to scale with
    // it, so a wide window does not waste most of the strip on air and a narrow one still
    // gets something usable to read.
    constexpr double kFraction = 0.22;
    constexpr int kMinPx = 180;
    constexpr int kMaxPx = 300;
    // The upper bound never leaves less than one pixel of content, which for a view under
    // 2*kMinPx wide pulls it below kMinPx -- std::clamp requires lo <= hi, so the lower
    // bound is capped to match rather than left to outrank it.
    const int hi = qMin(kMaxPx, qMax(1, width() - 1));
    const int lo = qMin(kMinPx, hi);
    return std::clamp(qRound(kFraction * width()), lo, hi);
}

// The rectangle the 3D content actually renders into: the full view, less a strip on the
// right when the quality histogram wants dedicated space there instead of floating over
// whatever would otherwise be drawn under it. Everything below -- tiles in both layer
// arrangements, and through them the camera aspect ratio, mouse hit-testing and the
// overlay widgets that follow a tile's rect -- is written against this instead of the raw
// viewport, so reserving the strip is the one change that moves all of it at once.
QRect RenderWidget::sceneContentRect(const QSize &viewportSize) const
{
    QRect rect(QPoint(0, 0), viewportSize);
    if (m_offscreenCaptureActive || !wantsQualityHistogramPanel() || width() <= 0)
        return rect;
    // The strip is decided once, in the logical pixels the panel is laid out in, and only
    // scaled here. Clamping it in each caller's own units instead would cap the device-pixel
    // strip at 300 under a panel 250 logical -- 500 device -- pixels wide on a Retina screen.
    const int strip = qRound(
        double(qualityHistogramPanelWidth()) * viewportSize.width() / double(width()));
    rect.setWidth(qMax(1, viewportSize.width() - strip));
    return rect;
}

std::vector<RenderWidget::ViewTile> RenderWidget::viewTiles(const QSize &viewportSize) const
{
    const QRect contentRect = sceneContentRect(viewportSize);
    const ViewTile wholeView { contentRect, -1 };
    if (m_renderSettings.layerArrangement != LayerArrangement::Grid
        || m_viewMode != ViewMode::Scene3D
        || !m_doc) {
        return { wholeView };
    }

    std::vector<int> layers;
    layers.reserve(size_t(m_doc->meshCount()));
    for (int i = 0; i < m_doc->meshCount(); ++i) {
        if (meshVisible(i))
            layers.push_back(i);
    }
    // One layer in a grid of one is the overlay arrangement with extra steps, and no layers
    // would ask the layout for zero tiles.
    if (layers.size() < 2)
        return { wholeView };

    // The shape follows the aspect of what is being drawn. On screen that is the widget,
    // scaled by the device pixel ratio, so the tiles the mouse is tested against are the
    // tiles that were rendered. A snapshot at some other aspect ratio reflows to suit
    // itself, which keeps a snapshot and its preview agreeing with each other. A headless
    // render context has no meaningful widget size (it keeps its container at 1x1 and
    // renders into a fixed-size buffer), and there the requested size is all there is.
    //
    // What the tiles aim for is the setting's: square, the window's own shape, or the shape
    // of the image being drawn. They differ only in a capture of another aspect than the
    // window, where "the window" is the widget and "the image" is the capture.
    const double drawnAspect = double(contentRect.width()) / double(qMax(1, contentRect.height()));
    double targetAspect = 1.0;
    switch (m_renderSettings.gridTileShape) {
    case GridTileShape::Square:
        break;
    case GridTileShape::MatchWindow:
        targetAspect = (m_offscreenCaptureActive && width() > 1 && height() > 1)
            ? double(width()) / double(height())
            : drawnAspect;
        break;
    case GridTileShape::MatchSnapshot:
        targetAspect = drawnAspect;
        break;
    }
    const ViewGridLayout::Shape shape =
        ViewGridLayout::chooseShape(int(layers.size()), contentRect.size(), targetAspect);
    const int inset = viewTileFrameInset(contentRect.size());

    // Tiles are inset on every side, so the gap between two of them is twice the inset.
    // Shrinking the whole grid by the same amount first gives the outer border that same
    // width, which is what makes the frame read as one deliberate grid instead of a middle
    // rule that happens to be thicker than the edges. Starting from contentRect rather than
    // the full viewport is what carries the histogram's reserved strip into the grid
    // arrangement too: the whole grid shrinks and shifts right along with it.
    QRect field = contentRect;
    if (field.width() > 4 * inset && field.height() > 4 * inset)
        field.adjust(inset, inset, -inset, -inset);
    const std::vector<QRect> rects =
        ViewGridLayout::tileRects(int(layers.size()), shape, field.size(), inset,
                                  m_renderSettings.gridLastRowAlignment);

    std::vector<ViewTile> tiles;
    tiles.reserve(layers.size());
    for (size_t i = 0; i < layers.size(); ++i)
        tiles.push_back(ViewTile { rects[i].translated(field.topLeft()), layers[i] });
    return tiles;
}

int RenderWidget::viewTileAt(const QPoint &point) const
{
    const std::vector<ViewTile> tiles = viewTiles(size());
    std::vector<QRect> rects;
    rects.reserve(tiles.size());
    for (const ViewTile &tile : tiles)
        rects.push_back(tile.rect);
    return ViewGridLayout::tileAt(rects, point);
}

bool RenderWidget::tileShowsMesh(const ViewTile &tile, int meshIndex)
{
    return tile.meshIndex < 0 || tile.meshIndex == meshIndex;
}

QRect RenderWidget::navigationTileRectAt(const QPointF &pos) const
{
    const std::vector<ViewTile> tiles = viewTiles(size());
    const QPoint point = pos.toPoint();
    for (const ViewTile &tile : tiles) {
        if (tile.rect.contains(point))
            return tile.rect;
    }
    return tiles[size_t(referenceTileIndex(tiles))].rect;
}

int RenderWidget::layerAtViewPoint(const QPoint &point) const
{
    const std::vector<ViewTile> tiles = viewTiles(size());
    for (const ViewTile &tile : tiles) {
        if (tile.rect.contains(point))
            return tile.meshIndex;
    }
    return -1;
}

int RenderWidget::referenceTileIndex(const std::vector<ViewTile> &tiles) const
{
    const int currentMeshIndex = m_doc ? m_doc->currentMeshIndex() : -1;
    for (size_t i = 0; i < tiles.size(); ++i) {
        if (tiles[i].meshIndex == currentMeshIndex)
            return int(i);
    }
    return 0;
}

void RenderWidget::copyPerMeshRenderModesFrom(const RenderWidget *other)
{
    if (!other || other == this)
        return;
    m_meshRenderModes = other->m_meshRenderModes;
    syncPerMeshRenderModesWithDocument();
    syncOverlaySettingsToCurrentMesh();
    update();
}

ViewState RenderWidget::captureViewState() const
{
    ViewState vs;
    vs.trackball      = m_trackball.state();
    vs.renderSettings = m_renderSettings;
    vs.meshRenderModes = m_meshRenderModes;
    return vs;
}

void RenderWidget::applySynchronizedTrackballState(const ViewTrackball::State &state)
{
    if (m_viewMode != ViewMode::Scene3D)
        return;
    cancelCenterAnimation();
    m_trackball.setState(state);
    m_reframeCameraRequested = false;
    m_resetTrackballRequested = false;
    m_lastBroadcastTrackballState = state;
    m_lastBroadcastTrackballStateValid = true;
    updateBoundingBoxCornersOverlay();
    update();
}

void RenderWidget::setLightRotation(const QQuaternion &rotation)
{
    if (qFuzzyCompare(m_lightRotation, rotation))
        return;
    m_lightRotation = rotation;
    m_lastBroadcastLightRotation = rotation; // taken from a peer: nothing to send back
    update();
}

void RenderWidget::restoreViewState(const ViewState &vs, bool restoreCamera)
{
    if (restoreCamera) {
        m_trackball.setState(vs.trackball);
        m_lastBroadcastTrackballState = vs.trackball;
        m_lastBroadcastTrackballStateValid = true;
        // Prevent the pending reframe from overriding the restored camera.
        m_reframeCameraRequested = false;
        m_resetTrackballRequested = false;
        cancelCenterAnimation();
    }

    m_meshRenderModes = vs.meshRenderModes;
    setRenderSettings(vs.renderSettings);   // also updates overlay panel + calls update()
    syncOverlaySettingsToCurrentMesh();
    update();
}

void RenderWidget::resetToDefaults()
{
    cancelCenterAnimation();
    m_cameraAnimActive = false;
    invalidateToolPick();
    if (m_activeTool)
        m_activeTool->cancelGesture();
    // Back to 3D first: the modes' own state is reset below, and 3D is always available.
    if (m_viewMode != ViewMode::Scene3D)
        setViewMode(ViewMode::Scene3D);

    // A default trackball, in the projection the preferences ask for. Its field of view and
    // clipping ratio, and the headlight, are applied from the preferences when the next layer
    // frames the camera (updateCameraFrameIfNeeded waits for one): the same path as Reset Camera.
    m_trackball = ViewTrackball();
    m_trackball.setProjection(preferenceProjection());
    m_lightRotation = QQuaternion();
    m_reframeCameraRequested = true;
    m_resetTrackballRequested = true;
    m_lastBroadcastTrackballStateValid = false;

    m_meshRenderModes.clear();
    m_meshVisibility.clear();
    ensureVisibilitySize();
    m_uvZoom = 1.0f;
    m_uvPan = QVector2D(0.5f, 0.5f);
    m_uvFitRequested = true;
    resetRasterView();
    m_rasterOpacities.clear();

    setRenderSettings(preferenceRenderSettings());
    syncPerMeshRenderModesWithDocument();
    syncOverlaySettingsToCurrentMesh();
    updateBoundingBoxCornersOverlay();
    update();
    emit layerOpacityChanged();
}

void RenderWidget::resetCameraToScene()
{
    if (m_viewMode == ViewMode::ParametrizationUV) {
        m_uvFitRequested = true;
        update();
        return;
    }
    cancelCenterAnimation();
    m_reframeCameraRequested = true;
    m_resetTrackballRequested = true;
    update();
}

QString RenderWidget::cameraStateJson() const
{
    // The scene's tile, which is the whole view unless the layers are in a grid.
    return ViewTrackball::cameraStateJson(m_trackball.state(), viewTiles(size()).front().rect.size());
}

bool RenderWidget::applyCameraStateJson(const QString &jsonText, QString *errorMessage)
{
    auto fail = [&](const QString &msg) {
        if (errorMessage)
            *errorMessage = msg;
        return false;
    };

    const QString trimmed = jsonText.trimmed();
    if (trimmed.isEmpty())
        return fail(tr("Clipboard is empty."));

    ViewTrackball::State state;
    QString parseErrorMsg;
    if (!ViewTrackball::stateFromCameraStateJson(trimmed, state, &parseErrorMsg))
        return fail(parseErrorMsg);

    m_trackball.setState(state);
    m_lastBroadcastTrackballState = state;
    m_lastBroadcastTrackballStateValid = true;
    cancelCenterAnimation();
    m_reframeCameraRequested = false;
    m_resetTrackballRequested = false;

    if (errorMessage)
        errorMessage->clear();
    update();
    return true;
}

QString RenderWidget::renderStateJson() const
{
    const ViewTrackball::State defaultTrackball;
    const RenderSettings defaultRenderSettings;

    QJsonObject root;
    root.insert(QStringLiteral("kind"), QStringLiteral("MeshLab.RenderState"));
    root.insert(QStringLiteral("version"), 1);
    if (m_viewMode != ViewMode::Scene3D)
        root.insert(QStringLiteral("view_mode"), viewModeToJson(m_viewMode));

    // Always written, even empty: an absent key keeps the importing view's own opacities, so
    // leaving it out would stop them from coming back.
    QJsonArray rasterOpacities;
    for (int i = 0; m_doc && i < m_doc->rasterCount(); ++i) {
        const std::uint64_t rasterId = m_doc->raster(i).rasterId;
        const auto it = m_rasterOpacities.find(rasterId);
        if (it == m_rasterOpacities.end())
            continue;
        QJsonObject entry;
        entry.insert(QStringLiteral("raster_id"), QString::number(qulonglong(rasterId)));
        entry.insert(QStringLiteral("opacity"), std::clamp(it->second, 0.0f, 1.0f));
        rasterOpacities.push_back(entry);
    }
    root.insert(QStringLiteral("raster_opacities"), rasterOpacities);

    const QJsonObject trackball = ViewTrackball::stateToJson(m_trackball.state(), &defaultTrackball);
    if (!trackball.isEmpty())
        root.insert(QStringLiteral("trackball"), trackball);

    const QJsonObject renderSettings = RenderSettingsJson::globalSettingsToJson(m_renderSettings, &defaultRenderSettings);
    if (!renderSettings.isEmpty())
        root.insert(QStringLiteral("render_settings"), renderSettings);

    QJsonArray meshVisibility;
    bool hasNonDefaultVisibility = false;
    for (bool v : m_meshVisibility)
        meshVisibility.push_back(v);
    for (bool v : m_meshVisibility) {
        if (!v) {
            hasNonDefaultVisibility = true;
            break;
        }
    }
    if (hasNonDefaultVisibility)
        root.insert(QStringLiteral("mesh_visibility"), meshVisibility);

    std::vector<std::uint64_t> meshIds;
    meshIds.reserve(m_meshRenderModes.size());
    for (const auto &kv : m_meshRenderModes)
        meshIds.push_back(kv.first);
    std::sort(meshIds.begin(), meshIds.end());

    QJsonArray meshRenderModes;
    for (std::uint64_t meshId : meshIds) {
        const auto it = m_meshRenderModes.find(meshId);
        if (it == m_meshRenderModes.end())
            continue;
        // Sparse against the mode the mesh gets on load, as applyRenderStateJson reads it.
        const PerMeshRenderSettings base = m_doc
            ? defaultRenderModeForMesh(m_doc->indexOfMeshId(meshId)) : PerMeshRenderSettings{};
        const QJsonObject sparseSettings = RenderSettingsJson::perMeshSettingsToJson(it->second, &base);
        if (sparseSettings.isEmpty())
            continue;
        QJsonObject mode;
        mode.insert(QStringLiteral("mesh_id"), QString::number(qulonglong(meshId)));
        mode.insert(QStringLiteral("settings"), sparseSettings);
        meshRenderModes.push_back(mode);
    }
    if (!meshRenderModes.isEmpty())
        root.insert(QStringLiteral("mesh_render_modes"), meshRenderModes);

    const int vpW = qMax(0, size().width());
    const int vpH = qMax(0, size().height());
    if (vpW > 0 || vpH > 0) {
        root.insert(
            QStringLiteral("viewport_px"),
            QJsonArray{vpW, vpH});
    }

    if (m_doc) {
        if (m_doc->currentMeshIndex() >= 0)
            root.insert(QStringLiteral("current_mesh_index"), m_doc->currentMeshIndex());
        if (m_doc->currentRasterIndex() >= 0)
            root.insert(QStringLiteral("current_raster_index"), m_doc->currentRasterIndex());
        if (m_doc->currentLayerKind() != CurrentLayerKind::None) {
            root.insert(
                QStringLiteral("current_layer_kind"),
                layerKindToJson(m_doc->currentLayerKind()));
        }
    }

    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

bool RenderWidget::applyRenderStateJson(const QString &jsonText, QString *errorMessage)
{
    auto fail = [&](const QString &msg) {
        if (errorMessage)
            *errorMessage = msg;
        return false;
    };

    const QString trimmed = jsonText.trimmed();
    if (trimmed.isEmpty())
        return fail(tr("Render-state JSON is empty."));

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(trimmed.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError)
        return fail(tr("Invalid JSON: %1").arg(parseError.errorString()));
    if (!doc.isObject())
        return fail(tr("Invalid render-state JSON: root must be an object."));

    const QJsonObject root = doc.object();
    if (root.contains(QStringLiteral("kind"))) {
        const QString kind = root.value(QStringLiteral("kind")).toString();
        if (!kind.isEmpty() && kind != QStringLiteral("MeshLab.RenderState")
            && kind != QStringLiteral("MeshLab.RenderState"))
            return fail(tr("Unsupported render-state JSON kind: %1").arg(kind));
    }

    ViewTrackball::State parsedTrackball;
    if (root.contains(QStringLiteral("trackball"))) {
        const QJsonValue value = root.value(QStringLiteral("trackball"));
        if (!value.isObject())
            return fail(tr("Invalid render-state JSON: 'trackball' must be an object."));
        QString parseMsg;
        if (!parseTrackballStateObject(value.toObject(), parsedTrackball, &parseMsg))
            return fail(parseMsg);
    }

    RenderSettings parsedRenderSettings;
    if (root.contains(QStringLiteral("render_settings"))) {
        const QJsonValue value = root.value(QStringLiteral("render_settings"));
        if (!value.isObject())
            return fail(tr("Invalid render-state JSON: 'render_settings' must be an object."));
        QString parseMsg;
        if (!RenderSettingsJson::parseGlobalSettings(value.toObject(), parsedRenderSettings, &parseMsg))
            return fail(parseMsg);
    }

    std::vector<bool> parsedVisibility;
    if (m_doc)
        parsedVisibility.assign(size_t(std::max(0, m_doc->meshCount())), true);
    else
        parsedVisibility = m_meshVisibility;
    if (root.contains(QStringLiteral("mesh_visibility"))) {
        const QJsonValue value = root.value(QStringLiteral("mesh_visibility"));
        if (!value.isArray())
            return fail(tr("Invalid render-state JSON: 'mesh_visibility' must be an array."));
        parsedVisibility.clear();
        const QJsonArray arr = value.toArray();
        parsedVisibility.reserve(size_t(arr.size()));
        for (const QJsonValue &v : arr) {
            if (!v.isBool())
                return fail(tr("Invalid render-state JSON: 'mesh_visibility' must contain bool values."));
            parsedVisibility.push_back(v.toBool());
        }
    }

    // Every mesh starts from the mode it gets on load -- points for a point cloud, edges
    // for a polyline -- and an entry's settings change only the keys it gives. Starting
    // from the bare struct instead drew a point cloud with fill only: nothing at all.
    std::unordered_map<std::uint64_t, PerMeshRenderSettings> parsedMeshModes;
    if (m_doc) {
        for (int i = 0; i < m_doc->meshCount(); ++i)
            parsedMeshModes[m_doc->mesh(i).meshId] = defaultRenderModeForMesh(i);
    }
    if (root.contains(QStringLiteral("mesh_render_modes"))) {
        const QJsonValue value = root.value(QStringLiteral("mesh_render_modes"));
        if (!value.isArray())
            return fail(tr("Invalid render-state JSON: 'mesh_render_modes' must be an array."));
        const QJsonArray arr = value.toArray();
        for (const QJsonValue &entryVal : arr) {
            if (!entryVal.isObject())
                return fail(tr("Invalid render-state JSON: each mesh_render_modes entry must be an object."));
            const QJsonObject entry = entryVal.toObject();
            if (!entry.contains(QStringLiteral("mesh_id")) || !entry.value(QStringLiteral("mesh_id")).isString()) {
                return fail(tr("Invalid render-state JSON: mesh_render_modes entries require a string 'mesh_id'."));
            }
            bool ok = false;
            const std::uint64_t meshId = entry.value(QStringLiteral("mesh_id")).toString().toULongLong(&ok);
            if (!ok || meshId == 0)
                return fail(tr("Invalid render-state JSON: mesh_render_modes.mesh_id is invalid."));
            const QJsonValue settingsValue = entry.value(QStringLiteral("settings"));
            if (!settingsValue.isObject())
                return fail(tr("Invalid render-state JSON: mesh_render_modes.settings must be an object."));
            const int meshIndex = m_doc ? m_doc->indexOfMeshId(meshId) : -1;
            PerMeshRenderSettings settings = defaultRenderModeForMesh(meshIndex);
            QString parseMsg;
            if (!RenderSettingsJson::parsePerMeshSettings(settingsValue.toObject(), settings, &parseMsg))
                return fail(parseMsg);
            parsedMeshModes[meshId] = settings;
        }
    }

    std::unordered_map<std::uint64_t, float> parsedRasterOpacities = m_rasterOpacities;
    const bool hasRasterOpacities = root.contains(QStringLiteral("raster_opacities"));
    if (hasRasterOpacities) {
        const QJsonValue value = root.value(QStringLiteral("raster_opacities"));
        if (!value.isArray())
            return fail(tr("Invalid render-state JSON: 'raster_opacities' must be an array."));
        parsedRasterOpacities.clear();
        for (const QJsonValue &entryVal : value.toArray()) {
            const QJsonObject entry = entryVal.toObject();
            bool ok = false;
            const std::uint64_t rasterId = entry.value(QStringLiteral("raster_id")).toString().toULongLong(&ok);
            float opacity = 1.0f;
            if (!entryVal.isObject() || !ok || rasterId == 0
                || !parseFloatValue(entry.value(QStringLiteral("opacity")), opacity))
                return fail(tr("Invalid render-state JSON: each raster_opacities entry needs a string "
                               "'raster_id' and a number 'opacity'."));
            parsedRasterOpacities[rasterId] = std::clamp(opacity, 0.0f, 1.0f);
        }
    }
    // Before raster_opacities, a state held one opacity for whichever raster the view showed:
    // it goes to the state's current raster.
    float legacyRasterOpacity = -1.0f;
    if (!hasRasterOpacities && root.contains(QStringLiteral("raster_opacity"))) {
        if (!parseFloatValue(root.value(QStringLiteral("raster_opacity")), legacyRasterOpacity))
            return fail(tr("Invalid render-state JSON: 'raster_opacity' must be a number."));
        legacyRasterOpacity = std::clamp(legacyRasterOpacity, 0.0f, 1.0f);
    }

    ViewMode parsedViewMode = m_viewMode;
    if (root.contains(QStringLiteral("view_mode"))) {
        if (!parseViewMode(root.value(QStringLiteral("view_mode")), parsedViewMode))
            return fail(tr("Invalid render-state JSON: unsupported 'view_mode'."));
    }

    int parsedCurrentMeshIndex = -1;
    int parsedCurrentRasterIndex = -1;
    CurrentLayerKind parsedCurrentLayerKind = CurrentLayerKind::None;
    if (m_doc && root.contains(QStringLiteral("current_mesh_index")))
        parsedCurrentMeshIndex = root.value(QStringLiteral("current_mesh_index")).toInt(-1);
    if (m_doc && root.contains(QStringLiteral("current_raster_index")))
        parsedCurrentRasterIndex = root.value(QStringLiteral("current_raster_index")).toInt(-1);
    if (m_doc && root.contains(QStringLiteral("current_layer_kind"))) {
        if (!parseLayerKind(root.value(QStringLiteral("current_layer_kind")), parsedCurrentLayerKind)) {
            return fail(tr("Invalid render-state JSON: unsupported 'current_layer_kind'."));
        }
    }

    if (m_doc) {
        m_doc->setCurrentMeshIndex(parsedCurrentMeshIndex);
        m_doc->setCurrentRasterIndex(parsedCurrentRasterIndex);
        if (parsedCurrentLayerKind == CurrentLayerKind::Mesh)
            m_doc->setCurrentMeshIndex(m_doc->currentMeshIndex());
        else if (parsedCurrentLayerKind == CurrentLayerKind::Raster)
            m_doc->setCurrentRasterIndex(m_doc->currentRasterIndex());
    }

    m_trackball.setState(parsedTrackball);
    m_lastBroadcastTrackballState = parsedTrackball;
    m_lastBroadcastTrackballStateValid = true;
    cancelCenterAnimation();
    m_reframeCameraRequested = false;
    m_resetTrackballRequested = false;

    m_meshRenderModes = std::move(parsedMeshModes);
    setMeshVisibilityState(parsedVisibility);
    if (legacyRasterOpacity >= 0.0f && m_doc && m_doc->currentRasterIndex() >= 0)
        parsedRasterOpacities[m_doc->raster(m_doc->currentRasterIndex()).rasterId] = legacyRasterOpacity;
    m_rasterOpacities = std::move(parsedRasterOpacities);
    setRenderSettings(parsedRenderSettings);
    syncOverlaySettingsToCurrentMesh();
    emit layerOpacityChanged();

    QString modeError;
    if (!setViewMode(parsedViewMode, &modeError))
        return fail(modeError);

    if (errorMessage)
        errorMessage->clear();
    update();
    return true;
}

CameraShot RenderWidget::cameraShotForViewport(const QSize &pixelSize) const
{
    if (pixelSize.width() <= 0 || pixelSize.height() <= 0)
        return {};

    CameraShot::VcgShot shot;
    const bool orthographic = m_trackball.isOrthographic();
    shot.Intrinsics.cameraType =
        orthographic ? vcg::Camera<float>::ORTHO : vcg::Camera<float>::PERSPECTIVE;
    shot.Intrinsics.ViewportPx = vcg::Point2i(pixelSize.width(), pixelSize.height());
    shot.Intrinsics.CenterPx =
        vcg::Point2f(float(pixelSize.width()) * 0.5f, float(pixelSize.height()) * 0.5f);
    // PixelSizeMm = 1 is a fictitious self-consistent calibration:
    // since FocalMm is computed from FOV and viewport height in the same unit system,
    // the angular mapping (pixel → camera‑plane ray direction) is correct.
    // The ratio FocalMm / PixelSizeMm determines angular resolution.
    shot.Intrinsics.PixelSizeMm = vcg::Point2f(1.0f, 1.0f);

    const float fovYRad = qDegreesToRadians(m_trackball.fovYDegrees());
    const float tanHalfFov = std::tan(0.5f * fovYRad);
    if (!(tanHalfFov > 0.0f) || !std::isfinite(tanHalfFov))
        return {};
    shot.Intrinsics.FocalMm = float(pixelSize.height()) / (2.0f * tanHalfFov);
    if (orthographic) {
        // The view volume is the height visible at the orbit centre, H = 2 * distance *
        // tan(fovY / 2), the same H a perspective view with this field of view frames; an
        // orthographic camera's PixelSizeMm is world units per pixel. FocalMm plays no part
        // in projecting, and keeps the perspective value so the shot reads back unchanged.
        const float worldPerPixel =
            2.0f * m_trackball.state().distance * tanHalfFov / float(pixelSize.height());
        if (!(worldPerPixel > 0.0f) || !std::isfinite(worldPerPixel))
            return {};
        shot.Intrinsics.PixelSizeMm = vcg::Point2f(worldPerPixel, worldPerPixel);
    }

    QVector3D eye = m_trackball.cameraEyePosition();
    const QVector3D viewDir = m_trackball.cameraViewDirection().normalized();
    const QVector3D up =
        m_trackball.state().rotation.conjugated().rotatedVector(QVector3D(0.0f, 1.0f, 0.0f)).normalized();
    if (viewDir.isNull() || up.isNull())
        return {};
    if (orthographic) {
        // Parallel rays do not care where along the axis the camera sits, but whoever uses
        // the shot -- a depth buffer, a projection filter -- takes depth <= 0 to mean
        // "behind the camera". The orbit eye can be inside the scene, so move the viewpoint
        // back along the axis until the whole scene is in front of it; the image is unchanged.
        const float clearance = 1.0e-3f * 2.0f * m_trackball.state().distance * tanHalfFov;
        const float nearDist = m_trackball.nearClipPlaneDistance();
        if (nearDist < clearance)
            eye -= viewDir * (clearance - nearDist);
    }

    const QVector3D at = eye + viewDir;
    shot.LookAt(
        eye.x(), eye.y(), eye.z(),
        at.x(), at.y(), at.z(),
        up.x(), up.y(), up.z());
    return CameraShot::fromVcgShot(shot);
}

bool RenderWidget::canCaptureSnapshotDepth() const
{
    return m_viewMode == ViewMode::Scene3D
        && m_renderSettings.layerArrangement != LayerArrangement::Grid;
}

QImage RenderWidget::renderOffscreenToImage(
    const QSize &pixelSize,
    bool transparentBackground,
    QString *errorMessage,
    SnapshotDepth *depth,
    bool includeNormals)
{
    auto fail = [&](const QString &msg) {
        if (errorMessage)
            *errorMessage = msg;
        return QImage();
    };

    if (pixelSize.width() <= 0 || pixelSize.height() <= 0)
        return fail(tr("Invalid snapshot resolution"));

    if (depth && !canCaptureSnapshotDepth())
        return fail(tr("Depth export requires a single 3D view."));

    const QSize oldFixedSize = fixedColorBufferSize();

    m_captureTransparentBackground = transparentBackground;
    m_offscreenCaptureActive = true;
    const auto restoreBackground = qScopeGuard([this] {
        m_captureTransparentBackground = false;
        m_offscreenCaptureActive = false;
    });

    setFixedColorBufferSize(pixelSize);
    update();

    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);

    const QMetaObject::Connection frameConn =
        QObject::connect(this, &RenderWidget::frameRendered, &loop,
            [&loop](float, float, bool, bool) { loop.quit(); });

    timeout.start(1500);
    loop.exec();
    QObject::disconnect(frameConn);

    // grabFramebuffer renders and completes its QRhi offscreen frame synchronously.
    // Request the geometry readback in that frame, alongside the color readback.
    QRhiReadbackResult geometry;
    m_snapshotDepthReadback = depth ? &geometry : nullptr;
    m_snapshotNormals = depth && includeNormals;
    QImage result = grabFramebuffer();
    m_snapshotDepthReadback = nullptr;
    m_snapshotNormals = false;

    setFixedColorBufferSize(oldFixedSize);
    update();

    if (result.isNull())
        return fail(tr("Render target capture failed"));
    if (depth) {
        constexpr qsizetype pixelBytes = 4 * sizeof(float);
        const qsizetype pixelCount = qsizetype(pixelSize.width()) * pixelSize.height();
        if (result.size() != pixelSize || geometry.pixelSize != pixelSize
            || geometry.format != QRhiTexture::RGBA32F || geometry.data.size() != pixelCount * pixelBytes)
            return fail(tr("The graphics device could not read back the depth image."));

        SnapshotDepth captured;
        captured.mask = QImage(pixelSize, QImage::Format_Grayscale8);
        if (captured.mask.isNull())
            return fail(tr("Could not allocate the depth mask."));
        captured.values.resize(size_t(pixelCount));
        if (includeNormals)
            captured.normals.resize(size_t(pixelCount) * 3);
        const int width = pixelSize.width();
        const int height = pixelSize.height();
        const bool flip = m_rhi->isYUpInFramebuffer();
        for (int y = 0; y < height; ++y) {
            const qsizetype sourceRow = flip ? height - 1 - y : y;
            const char *row = geometry.data.constData() + sourceRow * width * pixelBytes;
            uchar *mask = captured.mask.scanLine(y);
            for (int x = 0; x < width; ++x) {
                float pixel[4];
                std::memcpy(pixel, row + x * pixelBytes, pixelBytes);
                const size_t index = size_t(y) * width + x;
                captured.values[index] = pixel[3];
                if (includeNormals)
                    std::copy_n(pixel, 3, captured.normals.data() + index * 3);
                // Geometry has a unit normal in a normal capture, or a nonzero
                // logarithm whenever linear depth is zero in a depth-only capture.
                mask[x] = std::any_of(std::begin(pixel), std::end(pixel),
                                      [](float value) { return value != 0.0f; }) ? 255 : 0;
            }
        }
        *depth = std::move(captured);
    }
    // While the capture flag is still set, so the tiles come out as they were rendered.
    paintTileCaptions(result);

    if (errorMessage)
        errorMessage->clear();
    return result;
}

void RenderWidget::setPeerViewCameraProvider(
    std::function<std::vector<PeerViewCamera>()> provider)
{
    m_peerViewCameraProvider = std::move(provider);
}

bool RenderWidget::canSwitchToViewMode(ViewMode mode, QString *errorMessage) const
{
    if (mode == ViewMode::Scene3D) {
        if (errorMessage)
            errorMessage->clear();
        return true;
    }

    if (mode == ViewMode::ParametrizationUV) {
        const int meshIndex = m_doc ? m_doc->currentMeshIndex() : -1;
        if (!meshHasParametrization(meshIndex)) {
            if (errorMessage)
                *errorMessage = tr("Current mesh has no UV parametrization.");
            return false;
        }
        if (errorMessage)
            errorMessage->clear();
        return true;
    }

    if (mode == ViewMode::RasterImage) {
        const int rasterIndex = m_doc ? m_doc->currentRasterIndex() : -1;
        if (!m_doc || rasterIndex < 0 || rasterIndex >= m_doc->rasterCount()) {
            if (errorMessage)
                *errorMessage = tr("No current raster is available.");
            return false;
        }
        const Document::RasterEntry &rasterEntry = m_doc->raster(rasterIndex);
        const RasterPlane *plane = rasterEntry.currentPlane();
        if (!plane) {
            if (errorMessage)
                *errorMessage = tr("Current raster has no image plane.");
            return false;
        }
        if (plane->image.isNull() && plane->sourcePath.trimmed().isEmpty()) {
            if (errorMessage)
                *errorMessage = tr("Current raster has no image plane.");
            return false;
        }
        if (errorMessage)
            errorMessage->clear();
        return true;
    }

    if (errorMessage)
        errorMessage->clear();
    return true;
}

bool RenderWidget::setViewMode(ViewMode mode, QString *errorMessage)
{
    if (mode == m_viewMode) {
        if (errorMessage)
            errorMessage->clear();
        return true;
    }

    if (!canSwitchToViewMode(mode, errorMessage))
        return false;

    invalidateToolPick();
    if (m_activeTool)
        m_activeTool->cancelGesture();

    if (mode == ViewMode::ParametrizationUV) {
        m_depthPickPending = false;
        m_uvFitRequested = true;
    }
    if (mode == ViewMode::RasterImage) {
        const int rasterIndex = m_doc ? m_doc->currentRasterIndex() : -1;
        Document::RasterEntry &rasterEntry = m_doc->raster(rasterIndex);
        RasterPlane *plane = rasterEntry.currentPlane();
        Document::ensureRasterPlaneImage(rasterEntry, *plane);
        m_depthPickPending = false;
        resetRasterView();
    }

    m_viewMode = mode;
    // Outside the UV view the tick labels are hidden here, once, rather than every frame.
    if (mode != ViewMode::ParametrizationUV)
        updateUvScaleOverlay(QMatrix4x4(), QSize(), false);
    applyToolCursor();
    updateToolStrip();
    syncUvTextureGroupUi();
    if (m_overlayPanel)
        m_overlayPanel->setViewerModeUv(m_viewMode == ViewMode::ParametrizationUV);
    if (m_viewMode == ViewMode::Scene3D)
        updateBoundingBoxCornersOverlay();
    if (errorMessage)
        errorMessage->clear();
    layoutOverlayButtons();
    update();
    return true;
}

void RenderWidget::setCurrentView(bool current, bool showIndicator)
{
    m_isCurrentView = current;
    const bool highlighted = current && showIndicator;
    if (m_currentViewHighlighted == highlighted)
        return;
    m_currentViewHighlighted = highlighted;

    if (m_currentViewIndicator) {
        m_currentViewIndicator->setVisible(highlighted);
        if (highlighted)
            m_currentViewIndicator->raise();
    }
}

bool RenderWidget::centerCameraOnSelection()
{
    if (m_viewMode != ViewMode::Scene3D || !m_doc)
        return false;
    const int mi = m_doc->currentMeshIndex();
    if (mi < 0 || mi >= m_doc->meshCount())
        return false;
    const Document::MeshEntry &entry = m_doc->mesh(mi);
    const VCGMesh &mesh = entry.mesh;

    // Local-space bbox of the selection: selected vertices plus the vertices of
    // selected faces (a face selection may not set vertex flags).
    vcg::Box3f selBox;
    selBox.SetNull();
    for (const VCGVertex &v : mesh.vert)
        if (!v.IsD() && v.IsS())
            selBox.Add(v.cP());
    for (const VCGFace &f : mesh.face)
        if (!f.IsD() && f.IsS())
            for (int c = 0; c < 3; ++c)
                selBox.Add(f.cP(c));
    if (selBox.IsNull())
        return false;

    // Transform the 8 corners to world space to get the world center/radius
    // (handles the layer's rotation/scale/translation correctly).
    const QMatrix4x4 &tr = entry.transform;
    QVector3D wMin(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                   std::numeric_limits<float>::max());
    QVector3D wMax = -wMin;
    for (int i = 0; i < 8; ++i) {
        const QVector3D corner(
            (i & 1) ? selBox.max[0] : selBox.min[0],
            (i & 2) ? selBox.max[1] : selBox.min[1],
            (i & 4) ? selBox.max[2] : selBox.min[2]);
        const QVector3D w = tr.map(corner);
        wMin.setX(std::min(wMin.x(), w.x())); wMax.setX(std::max(wMax.x(), w.x()));
        wMin.setY(std::min(wMin.y(), w.y())); wMax.setY(std::max(wMax.y(), w.y()));
        wMin.setZ(std::min(wMin.z(), w.z())); wMax.setZ(std::max(wMax.z(), w.z()));
    }
    const QVector3D centerWorld = (wMin + wMax) * 0.5f;
    float radiusWorld = (wMax - wMin).length() * 0.5f;
    if (radiusWorld < 1e-5f) // single-point / degenerate selection
        radiusWorld = std::max(1e-4f, mesh.bbox.Diag() * 0.05f);

    // Distance that frames the selection with a little padding ("zoom a bit").
    const float fovY = qDegreesToRadians(m_trackball.fovYDegrees());
    const float distance = radiusWorld / std::tan(fovY * 0.5f) * 1.3f;

    cancelCenterAnimation();
    // Apply zoom (radius/distance) keeping the current center, then animate the
    // center pan to the selection so the transition reads clearly.
    m_trackball.setFrame(m_trackball.center(), radiusWorld, distance);
    startCenterAnimation(centerWorld);
    emitCameraStateChangedIfNeeded();
    update();
    return true;
}

ViewTrackball::EyeFraming RenderWidget::frameSceneFromEye()
{
    ViewTrackball::State target;
    float aspect = 0.0f;
    const ViewTrackball::EyeFraming result = fitSceneFromEye(target, aspect, false);
    if (result == ViewTrackball::EyeFraming::Framed) {
        cancelCenterAnimation();
        startCameraAnimation(target, true, 450);
    }
    return result;
}

ViewTrackball::EyeFraming RenderWidget::fitSceneFromEye(ViewTrackball::State &camera, float &aspect,
                                                        bool fitAspect) const
{
    if (m_viewMode != ViewMode::Scene3D || !m_doc)
        return ViewTrackball::EyeFraming::NoPoints;
    std::vector<QVector3D> points;
    for (int i = 0; i < m_doc->meshCount(); ++i) {
        if (!meshVisible(i))
            continue;
        const Document::MeshEntry &entry = m_doc->mesh(i);
        points.reserve(points.size() + size_t(entry.mesh.vn));
        for (const VCGVertex &v : entry.mesh.vert)
            if (!v.IsD())
                points.push_back(entry.transform.map(QVector3D(v.cP()[0], v.cP()[1], v.cP()[2])));
    }
    const QRect tile = viewTiles(size()).front().rect;
    if (!fitAspect)
        aspect = float(tile.width()) / float(std::max(1, tile.height()));
    // Fitted on a copy, from where the camera is now.
    ViewTrackball fitted = m_trackball;
    const ViewTrackball::EyeFraming result = fitted.frameFromEye(points, aspect, fitAspect);
    if (result == ViewTrackball::EyeFraming::Framed)
        camera = fitted.state();
    return result;
}

void RenderWidget::startCenterAnimation(const QVector3D &targetCenter)
{
    const QVector3D currentCenter = m_trackball.center();
    if ((targetCenter - currentCenter).lengthSquared() < 1e-12f) {
        m_trackball.setCenter(targetCenter);
        m_centerAnimActive = false;
        return;
    }

    m_centerAnimStart = currentCenter;
    m_centerAnimTarget = targetCenter;
    m_centerAnimTimer.restart();
    m_centerAnimActive = true;
    update();
}

void RenderWidget::cancelCenterAnimation()
{
    m_centerAnimActive = false;
}

void RenderWidget::advanceCenterAnimation()
{
    if (!m_centerAnimActive)
        return;
    if (!m_centerAnimTimer.isValid())
        m_centerAnimTimer.start();

    const float t = std::clamp(
        float(m_centerAnimTimer.elapsed()) / float(qMax(1, m_centerAnimDurationMs)),
        0.0f,
        1.0f);
    const float eased = (t < 0.5f)
        ? (4.0f * t * t * t)
        : (1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) / 2.0f);
    const QVector3D c = m_centerAnimStart + (m_centerAnimTarget - m_centerAnimStart) * eased;
    m_trackball.setCenter(c);

    if (t >= 1.0f) {
        m_trackball.setCenter(m_centerAnimTarget);
        m_centerAnimActive = false;
    } else {
        update();
    }
}

// A drag records the rotation it started from, so the animation has to be shut
// down before the drag begins rather than self-cancelling a frame later: one
// animated frame in between would leave that recorded start stale and the view
// would jump on the first movement.
void RenderWidget::cancelCameraAnimation()
{
    m_cameraAnimActive = false;
}

void RenderWidget::animateCameraTo(const ViewTrackball::State &target)
{
    if (m_viewMode != ViewMode::Scene3D)
        return;
    cancelCenterAnimation();
    // A camera that keeps the eye turns about it, as Frame Scene from Here does; any other
    // orbits towards the new one.
    const auto eyeOf = [](const ViewTrackball::State &s) {
        return s.center + s.rotation.conjugated().rotatedVector(QVector3D(0.0f, 0.0f, s.distance));
    };
    const ViewTrackball::State current = m_trackball.state();
    const bool aboutEye =
        (eyeOf(target) - eyeOf(current)).length() <= 1e-5f * std::max(current.radius, target.radius);
    startCameraAnimation(target, aboutEye, 450);
}

void RenderWidget::startCameraAnimation(const ViewTrackball::State &target, bool aboutEye, int durationMs)
{
    m_cameraAnimStart = m_trackball.state();
    m_cameraAnimTarget = target;
    m_cameraAnimLastApplied = m_cameraAnimStart;
    m_cameraAnimAboutEye = aboutEye;
    m_cameraAnimDurationMs = durationMs;
    m_cameraAnimTimer.restart();
    m_cameraAnimActive = true;
    update();
}

void RenderWidget::advanceCameraAnimation()
{
    if (!m_cameraAnimActive)
        return;

    // Whatever else moves the camera wins: if the camera is no longer the one
    // written last frame, a drag or a restored view has overtaken the animation
    // and it should drop out rather than fight for the trackball. Cheaper and
    // harder to get wrong than cancelling from every navigation path.
    if (!fuzzyStateEqual(m_trackball.state(), m_cameraAnimLastApplied)) {
        m_cameraAnimActive = false;
        return;
    }

    if (!m_cameraAnimTimer.isValid())
        m_cameraAnimTimer.start();

    const float t = std::clamp(
        float(m_cameraAnimTimer.elapsed()) / float(qMax(1, m_cameraAnimDurationMs)),
        0.0f,
        1.0f);
    const float eased = (t < 0.5f)
        ? (4.0f * t * t * t)
        : (1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) / 2.0f);

    ViewTrackball::State st = m_cameraAnimTarget;
    if (t < 1.0f) {
        const ViewTrackball::State &a = m_cameraAnimStart;
        const ViewTrackball::State &b = m_cameraAnimTarget;
        const auto lerp = [eased](auto x, auto y) { return x + (y - x) * eased; };
        st.rotation = QQuaternion::slerp(a.rotation, b.rotation, eased);
        st.distance = lerp(a.distance, b.distance);
        st.radius = lerp(a.radius, b.radius);
        const float tanA = std::tan(0.5f * qDegreesToRadians(a.fovYDeg));
        const float tanB = std::tan(0.5f * qDegreesToRadians(b.fovYDeg));
        st.fovYDeg = qRadiansToDegrees(2.0f * std::atan(tanA * std::pow(tanB / tanA, eased)));
        // About the eye, the centre follows the axis as it turns; lerping it would let the eye
        // wander off and come back.
        const QVector3D eye = a.center + a.rotation.conjugated().rotatedVector(QVector3D(0.0f, 0.0f, a.distance));
        st.center = m_cameraAnimAboutEye
            ? eye + st.rotation.conjugated().rotatedVector(QVector3D(0.0f, 0.0f, -st.distance))
            : lerp(a.center, b.center);
    }
    m_trackball.setState(st);
    // Read back: setState normalizes, and the comparison above must match it.
    m_cameraAnimLastApplied = m_trackball.state();

    if (t >= 1.0f)
        m_cameraAnimActive = false;
    else
        update();
}

void RenderWidget::createOverlayButtons()
{
    m_overlayPanel = new RenderOverlayPanel(this);
    m_overlayPanel->setViewerModeUv(m_viewMode == ViewMode::ParametrizationUV);
    m_overlayPanel->setGlobalSettings(m_renderSettings);

    m_axisGizmo = new ViewAxisGizmo(this);
    connect(m_axisGizmo, &ViewAxisGizmo::axisPicked, this, &RenderWidget::snapCameraToAxis);
    connect(m_axisGizmo, &ViewAxisGizmo::orbitBegan, this, &RenderWidget::beginGizmoOrbit);
    connect(m_axisGizmo, &ViewAxisGizmo::orbitMoved, this, &RenderWidget::updateGizmoOrbit);
    connect(m_axisGizmo, &ViewAxisGizmo::orbitEnded, this, &RenderWidget::endGizmoOrbit);
    m_lightGizmo = new LightGizmo(this);
    auto makeCornerLabel = [this](const QColor &textColor) {
        auto *label = new QLabel(this);
        label->setVisible(false);
        label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        label->setTextInteractionFlags(Qt::NoTextInteraction);
        label->setWordWrap(false);
        label->setStyleSheet(QStringLiteral(
            "QLabel {"
            "  color: rgba(%1,%2,%3,245);"
            "  background: rgba(20,20,20,170);"
            "  border: 1px solid rgba(90,90,90,180);"
            "  border-radius: 4px;"
            "  padding: 2px 4px;"
            "}")
                                 .arg(textColor.red())
                                 .arg(textColor.green())
                                 .arg(textColor.blue()));
        return label;
    };
    m_bboxMinCornerOverlayLabel = makeCornerLabel(QColor(140, 220, 255));
    m_bboxMaxCornerOverlayLabel = makeCornerLabel(QColor(255, 210, 140));
    m_bboxDimXOverlayLabel = makeCornerLabel(QColor(255, 150, 150));
    m_bboxDimYOverlayLabel = makeCornerLabel(QColor(150, 255, 170));
    m_bboxDimZOverlayLabel = makeCornerLabel(QColor(150, 190, 255));
    m_qualityHistogramOverlayLabel = new QLabel(this);
    m_qualityHistogramOverlayLabel->setVisible(false);
    m_qualityHistogramOverlayLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_qualityHistogramOverlayLabel->setStyleSheet(QStringLiteral(
        "QLabel {"
        "  background: rgba(20,20,20,120);"
        "  border: 1px solid rgba(90,90,90,140);"
        "  border-radius: 4px;"
        "  padding: 2px;"
        "}"));
    m_decoratorInfoOverlayLabel = new QLabel(this);
    m_decoratorInfoOverlayLabel->setVisible(false);
    m_decoratorInfoOverlayLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_decoratorInfoOverlayLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_decoratorInfoOverlayLabel->setStyleSheet(QStringLiteral(
        "QLabel {"
        "  color: rgba(246,246,250,248);"
        "  background: rgba(20,20,24,188);"
        "  border: 1px solid rgba(110,110,122,190);"
        "  border-radius: 6px;"
        "  padding: 5px 9px;"
        "}"));

    m_helpOverlayLabel = new QLabel(this);
    m_helpOverlayLabel->setVisible(false);
    m_helpOverlayLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_helpOverlayLabel->setTextFormat(Qt::RichText);
    m_helpOverlayLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_helpOverlayLabel->setWordWrap(true);
    m_helpOverlayLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_helpOverlayLabel->setStyleSheet(QStringLiteral(
        "QLabel {"
        "  color: rgba(245,245,248,245);"
        "  background: rgba(18,18,22,178);"
        "  border: 1px solid rgba(96,96,108,185);"
        "  border-radius: 8px;"
        "  padding: 10px 12px;"
        "}"));
    m_helpOverlayLabel->setText(quickHelpOverlayHtml());
    m_toolStrip = new ToolStrip(this);
    m_toolStrip->setVisible(false);
    // A press on the strip is a press in this view: it becomes the current one, and takes the
    // keys, as it would had the press landed on the scene.
    connect(m_toolStrip, &ToolStrip::pressed, this, [this] {
        emit viewActivated(this);
        setFocus(Qt::MouseFocusReason);
    });
    connect(m_toolStrip, &ToolStrip::controlClicked, this,
            [this](const QString &id, Qt::KeyboardModifiers modifiers) {
        if (id == ToolStrip::kCameraId) {
            toggleToolSuspended();
        } else if (id == ToolStrip::kExitId) {
            cancelGestureOrExitTool();
        } else {
            triggerToolControl(id, modifiers);
        }
    });

    m_interactionStatusOverlayLabel = new QLabel(this);
    m_interactionStatusOverlayLabel->setVisible(false);
    m_interactionStatusOverlayLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_interactionStatusOverlayLabel->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
    m_interactionStatusOverlayLabel->setStyleSheet(QStringLiteral(
        "QLabel {"
        "  color: rgba(246,246,250,248);"
        "  background: rgba(20,20,24,188);"
        "  border: 1px solid rgba(110,110,122,190);"
        "  border-radius: 6px;"
        "  padding: 5px 10px;"
        "}"));
    m_layerClickTimer = new QTimer(this);
    m_layerClickTimer->setSingleShot(true);
    connect(m_layerClickTimer, &QTimer::timeout, this, [this]() {
        // A raster's camera is a few lines, too thin for the depth pick: it is tested on the
        // screen first, and a click on one makes that raster current instead of a mesh.
        const int raster = rasterFrustumAt(m_layerClickPos);
        if (raster < 0) {
            scheduleDepthPick(m_layerClickPos, PickPurpose::CurrentLayer);
            return;
        }
        if (raster != m_doc->currentRasterIndex() || m_doc->currentLayerKind() != CurrentLayerKind::Raster) {
            m_doc->setCurrentRasterIndex(raster);
            showInteractionStatusOverlay(tr("Current raster: %1").arg(m_doc->raster(raster).name));
        }
    });
    m_clipPlaneGizmoDwellTimer = new QTimer(this);
    m_clipPlaneGizmoDwellTimer->setSingleShot(true);
    // One repaint when the dwell expires, to take the grid back down.
    connect(m_clipPlaneGizmoDwellTimer, &QTimer::timeout, this, [this]() { update(); });

    m_interactionStatusOverlayTimer = new QTimer(this);
    m_interactionStatusOverlayTimer->setSingleShot(true);
    connect(m_interactionStatusOverlayTimer, &QTimer::timeout, this, [this]() {
        if (m_interactionStatusOverlayLabel)
            m_interactionStatusOverlayLabel->hide();
    });
    for (int i = 0; i <= 10; ++i) {
        auto *xLabel = new QLabel(this);
        xLabel->setVisible(false);
        xLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        xLabel->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
        xLabel->setStyleSheet(QStringLiteral(
            "QLabel {"
            "  color: rgba(240,240,245,230);"
            "  background: transparent;"
            "  border: none;"
            "  padding: 0px;"
            "}"));
        xLabel->setText(QString::number(i / 10.0f, 'f', 1));
        m_uvScaleXTickLabels[size_t(i)] = xLabel;

        auto *yLabel = new QLabel(this);
        yLabel->setVisible(false);
        yLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        yLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        yLabel->setStyleSheet(QStringLiteral(
            "QLabel {"
            "  color: rgba(240,240,245,230);"
            "  background: transparent;"
            "  border: none;"
            "  padding: 0px;"
            "}"));
        yLabel->setText(QString::number(i / 10.0f, 'f', 1));
        m_uvScaleYTickLabels[size_t(i)] = yLabel;
    }

    connect(
        m_overlayPanel,
        &RenderOverlayPanel::clipPlaneApplyToCurrentLayerRequested,
        this,
        &RenderWidget::applyClipPlaneToCurrentLayer);

    connect(m_overlayPanel, &RenderOverlayPanel::clipPlaneFreezeToViewRequested, this,
            [this]() {
        // The direction the plane has this instant, made permanent. Reading it from the
        // resolved plane rather than from the camera keeps a frozen custom plane frozen,
        // so pressing the button twice does not change anything.
        QVector3D normal = m_frameClipPlane.toVector3D();
        if (normal.isNull())
            normal = m_trackball.cameraViewDirection();
        if (normal.isNull())
            return;
        RenderSettings next = m_renderSettings;
        // The stored axis is the unflipped one; the flip is applied on top of it, so
        // undoing the flip here would make the button change what you see.
        next.clipPlaneCustomAxis = next.clipPlaneFlipped ? -normal : normal;
        next.clipPlaneAxis = ClipPlaneAxis::Custom;
        setRenderSettings(next);
        showInteractionStatusOverlay(tr("Clipping plane frozen to the current view"));
    });

    connect(m_overlayPanel, &RenderOverlayPanel::globalSettingsChanged, this,
            [this](const RenderSettings &settings) {
        emit viewActivated(this);
        const RenderSettings prev = m_renderSettings;
        RenderSettings next = settings;
        bool adjustedFixedRange = false;
        if (!prev.qualityHistogramFixedRange && next.qualityHistogramFixedRange) {
            const int meshIndex = m_doc ? m_doc->currentMeshIndex() : -1;
            const QualityElement element = meshIndex >= 0 && meshIndex < m_doc->meshCount()
                ? histogramQualityElement(m_doc->mesh(meshIndex), next.qualityHistogramSource)
                : QualityElement::None;
            const RenderQualityRange range = element != QualityElement::None
                ? sampledQualityRange(meshIndex, element) : RenderQualityRange{};
            if (range.valid) {
                next.qualityHistogramMin = range.minV;
                next.qualityHistogramMax = range.maxV;
                adjustedFixedRange = (next != settings);
            }
        }
        m_renderSettings = next;
        if (adjustedFixedRange)
            m_overlayPanel->setGlobalSettings(m_renderSettings);

        updateBoundingBoxCornersOverlay();
        updateQualityHistogramOverlay();
        update();
        layoutOverlayButtons();
    });
    connect(
        m_overlayPanel,
        &RenderOverlayPanel::bakeQualityMappingToVertexColorRequested,
        this,
        &RenderWidget::bakeCurrentQualityMappingToVertexColor);

    connect(m_overlayPanel, &RenderOverlayPanel::meshSettingsChanged, this,
            [this](const PerMeshRenderSettings &meshSettings) {
        emit viewActivated(this);
        const int meshIndex = m_doc ? m_doc->currentMeshIndex() : -1;
        if (m_doc && meshIndex >= 0 && meshIndex < m_doc->meshCount()) {
            const Document::MeshEntry &entry = m_doc->mesh(meshIndex);
            PerMeshRenderSettings applied = meshSettings;
            // The first switch to object-space points has no size to use yet: start from
            // the spacing a mesh of this many points would have if they were spread evenly
            // over its bounding box's extent, which is the scale at which the dots just touch.
            if (applied.pointSizeObjectSpace && applied.pointObjectSize <= 0.0f) {
                const float diagonal = entry.mesh.bbox.IsNull() ? 1.0f : float(entry.mesh.bbox.Diag());
                const float spacing = diagonal / std::sqrt(float(qMax(1, entry.mesh.VN())));
                // Two significant digits: a number someone can read and nudge.
                const float magnitude = std::pow(10.0f, std::floor(std::log10(qMax(spacing, 1e-12f))) - 1.0f);
                applied.pointObjectSize = std::max(magnitude, std::round(spacing / magnitude) * magnitude);
                QTimer::singleShot(0, this, [this, applied] {
                    if (m_overlayPanel)
                        m_overlayPanel->setMeshSettings(applied);
                });
            }
            m_meshRenderModes[entry.meshId] = applied;
            emit layerOpacityChanged();
        }
        updateBoundingBoxCornersOverlay();
        // A decorator toggle changes whether the info panel should be shown.
        updateDecoratorInfoOverlay();
        update();
        layoutOverlayButtons();
    });

    connect(m_overlayPanel, &RenderOverlayPanel::applyToAllMeshesRequested, this,
            [this](const PerMeshRenderSettings &meshSettings, RenderPass pass) {
        if (!m_doc) return;
        emit viewActivated(this);
        for (int i = 0; i < m_doc->meshCount(); ++i) {
            if (!m_doc->mesh(i).visible) continue;
            const std::uint64_t meshId = m_doc->mesh(i).meshId;
            PerMeshRenderSettings &dst = m_meshRenderModes[meshId];
            switch (pass) {
            case RenderPass::BoundingBox:
                dst.showBoundingBox = meshSettings.showBoundingBox;
                dst.boundingBoxStyle = meshSettings.boundingBoxStyle;
                dst.bboxWireColor   = meshSettings.bboxWireColor;
                break;
            case RenderPass::Points:
                dst.showPoints     = meshSettings.showPoints;
                dst.pointColor     = meshSettings.pointColor;
                dst.pointSize      = meshSettings.pointSize;
                dst.pointSizeObjectSpace = meshSettings.pointSizeObjectSpace;
                dst.pointObjectSize = meshSettings.pointObjectSize;
                dst.pointColorSource = meshSettings.pointColorSource;
                dst.pointLighting  = meshSettings.pointLighting;
                break;
            case RenderPass::Edges:
                dst.showEdges      = meshSettings.showEdges;
                dst.edgeColor      = meshSettings.edgeColor;
                dst.edgeSize       = meshSettings.edgeSize;
                dst.edgeColorSource = meshSettings.edgeColorSource;
                break;
            case RenderPass::Wireframe:
                dst.showWire       = meshSettings.showWire;
                dst.wireColor      = meshSettings.wireColor;
                dst.wireSize       = meshSettings.wireSize;
                dst.wireLighting   = meshSettings.wireLighting;
                dst.wireBackfaceCulling = meshSettings.wireBackfaceCulling;
                dst.wireRespectFaux = meshSettings.wireRespectFaux;
                break;
            case RenderPass::Fill:
                dst.showFill       = meshSettings.showFill;
                dst.fillColor      = meshSettings.fillColor;
                dst.fillLighting   = meshSettings.fillLighting;
                dst.fillBackfaceCulling = meshSettings.fillBackfaceCulling;
                dst.fillBackLighting = meshSettings.fillBackLighting;
                dst.fillTextureNearestSampling = meshSettings.fillTextureNearestSampling;
                dst.fillOpacity    = meshSettings.fillOpacity;
                dst.fillTransparency = meshSettings.fillTransparency;
                dst.fillMaterial   = meshSettings.fillMaterial;
                dst.fillPlain      = meshSettings.fillPlain;
                dst.fillPbr        = meshSettings.fillPbr;
                break;
            case RenderPass::Selection:
                dst.showSelection         = meshSettings.showSelection;
                dst.showSelectionVertices = meshSettings.showSelectionVertices;
                dst.showSelectionEdges    = meshSettings.showSelectionEdges;
                dst.showSelectionFaces    = meshSettings.showSelectionFaces;
                dst.selectionPointSize    = meshSettings.selectionPointSize;
                break;
            case RenderPass::DecoratorNormals:
                dst.decoratorNormals              = meshSettings.decoratorNormals;
                dst.decoratorVertexNormals        = meshSettings.decoratorVertexNormals;
                dst.decoratorVertexNormalColor    = meshSettings.decoratorVertexNormalColor;
                dst.decoratorFaceNormals          = meshSettings.decoratorFaceNormals;
                dst.decoratorFaceNormalColor      = meshSettings.decoratorFaceNormalColor;
                dst.decoratorCurvatureDir         = meshSettings.decoratorCurvatureDir;
                dst.decoratorCurvatureDirPD1Color = meshSettings.decoratorCurvatureDirPD1Color;
                dst.decoratorCurvatureDirPD2Color = meshSettings.decoratorCurvatureDirPD2Color;
                break;
            case RenderPass::DecoratorBoundary:
                // Not showDecoratorInfo: the info panel on the same page belongs to the
                // view, so there is nothing per-layer to copy for it.
                dst.decoratorBoundary               = meshSettings.decoratorBoundary;
                dst.decoratorBoundaryEdges          = meshSettings.decoratorBoundaryEdges;
                dst.decoratorBoundaryEdgeColor      = meshSettings.decoratorBoundaryEdgeColor;
                dst.decoratorTextureSeams           = meshSettings.decoratorTextureSeams;
                dst.decoratorTextureSeamColor       = meshSettings.decoratorTextureSeamColor;
                dst.decoratorNonManifoldEdges       = meshSettings.decoratorNonManifoldEdges;
                dst.decoratorNonManifoldEdgeColor   = meshSettings.decoratorNonManifoldEdgeColor;
                dst.decoratorNonManifoldVertices    = meshSettings.decoratorNonManifoldVertices;
                dst.decoratorNonManifoldVertexColor = meshSettings.decoratorNonManifoldVertexColor;
                dst.decoratorBoundaryWidth          = meshSettings.decoratorBoundaryWidth;
                break;
            default: break;
            }
        }
        // The corner labels stay up while any visible layer shows its box, so switching the
        // box off everywhere at once has to take them down here as well.
        updateBoundingBoxCornersOverlay();
        update();
        if (pass == RenderPass::Fill)
            emit layerOpacityChanged();
    });

    updateBoundingBoxCornersOverlay();
    updateQualityHistogramOverlay();
    layoutOverlayButtons();
}

namespace {

// The tile captions exist twice -- as labels on screen and painted into a capture -- so what
// they say and how they look is decided here, once. Sizes are in logical pixels; the capture
// path multiplies them by how much larger than the window the image is.
constexpr int kCaptionPaddingX = 8;
constexpr int kCaptionPaddingY = 2;
constexpr int kCaptionBorder = 1;
constexpr int kCaptionRadius = 5;
constexpr int kCaptionMargin = 6;
// Past a certain number of layers the tiles are too small for a caption to be anything but
// an obstruction -- all label and no picture.
constexpr int kCaptionMinTileWidth = 130;
constexpr int kCaptionMinTileHeight = 90;
// The tile size a caption at its on-screen size is comfortable in: in a capture, smaller
// tiles shrink the caption in proportion instead of losing it.
constexpr int kCaptionNaturalTileWidth = 150;
constexpr int kCaptionNaturalTileHeight = 100;
// Held well short of the full width: a caption stretching the whole way across reads as a
// banner over the picture rather than a label on it.
constexpr double kCaptionMaxWidthFraction = 0.75;

struct CaptionColors {
    QColor fill;
    QColor border;
    QColor text;
};

CaptionColors captionColors(bool isCurrent, const QColor &accent)
{
    CaptionColors c;
    c.text = QColor(246, 246, 250, 248);
    c.fill = isCurrent ? QColor(accent.red(), accent.green(), accent.blue(), 210)
                       : QColor(20, 20, 24, 188);
    c.border = isCurrent ? QColor(255, 255, 255, 150) : QColor(110, 110, 122, 190);
    return c;
}

QString cssRgba(const QColor &c)
{
    return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
}

// A layer name is usually a file name and routinely wider than a tile, so elide it; the
// middle of a file name is the part you least need to see.
QString captionText(const QString &name, double tileWidth, const QFontMetrics &metrics, double scale)
{
    const int chrome = int(2 * (kCaptionPaddingX + kCaptionBorder) * scale);
    const int available = int(kCaptionMaxWidthFraction * tileWidth);
    return metrics.elidedText(name, Qt::ElideMiddle, qMax(int(16 * scale), available - chrome));
}

} // namespace

void RenderWidget::updateTileOverlays()
{
    const std::vector<ViewTile> tiles = viewTiles(size());
    // One tile is the overlay arrangement: naming the only layer on screen would just be
    // furniture, and the layer panel already says which one is current.
    const bool grid = tiles.size() > 1;
    const bool captions = grid && m_renderSettings.showGridCaptions;
    const int currentMeshIndex = m_doc ? m_doc->currentMeshIndex() : -1;

    if (captions) {
        while (m_tileCaptionLabels.size() < tiles.size()) {
            auto *label = new QLabel(this);
            label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            label->setTextInteractionFlags(Qt::NoTextInteraction);
            label->setAlignment(Qt::AlignCenter);
            m_tileCaptionLabels.push_back(label);
        }
    }

    for (std::size_t i = 0; i < m_tileCaptionLabels.size(); ++i) {
        QLabel *label = m_tileCaptionLabels[i];
        if (!label)
            continue;
        if (!captions || i >= tiles.size()) {
            label->hide();
            continue;
        }

        const ViewTile &tile = tiles[i];
        const int meshIndex = tile.meshIndex;
        if (!m_doc || meshIndex < 0 || meshIndex >= m_doc->meshCount()) {
            label->hide();
            continue;
        }
        if (tile.rect.width() < kCaptionMinTileWidth
            || tile.rect.height() < kCaptionMinTileHeight) {
            label->hide();
            continue;
        }

        const CaptionColors colors =
            captionColors(meshIndex == currentMeshIndex, m_renderSettings.currentMeshOutlineColor);
        label->setStyleSheet(QStringLiteral(
            "QLabel {"
            "  color: %1;"
            "  background: %2;"
            "  border: %3px solid %4;"
            "  border-radius: %5px;"
            "  padding: %6px %7px;"
            "}")
            .arg(cssRgba(colors.text), cssRgba(colors.fill))
            .arg(kCaptionBorder)
            .arg(cssRgba(colors.border))
            .arg(kCaptionRadius)
            .arg(kCaptionPaddingY)
            .arg(kCaptionPaddingX));

        label->setText(captionText(
            m_doc->mesh(meshIndex).name, tile.rect.width(), QFontMetrics(label->font()), 1.0));
        label->adjustSize();

        // Bottom centre: the view's own corners are already spoken for -- settings panel,
        // axis gizmo, tool badge -- and under the picture is where a caption belongs anyway.
        const int x = tile.rect.x() + (tile.rect.width() - label->width()) / 2;
        const int y = tile.rect.bottom() - label->height() - kCaptionMargin + 1;
        label->move(qMax(tile.rect.x(), x), qMax(tile.rect.y(), y));
        label->show();
        // Under the settings panel and the other overlays, which are raised after this runs:
        // a caption is part of the picture, not something to float over the panel.
        label->lower();
    }

    if (!m_currentTileIndicator) {
        m_currentTileIndicator = new QWidget(this);
        m_currentTileIndicator->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        m_currentTileIndicator->hide();
    }
    int currentTile = -1;
    for (std::size_t i = 0; grid && i < tiles.size(); ++i) {
        if (tiles[i].meshIndex == currentMeshIndex)
            currentTile = int(i);
    }
    if (currentTile < 0) {
        m_currentTileIndicator->hide();
    } else {
        const QColor accent = m_renderSettings.currentMeshOutlineColor;
        m_currentTileIndicator->setStyleSheet(QStringLiteral(
            "QWidget {"
            "  background: transparent;"
            "  border: 1px solid rgba(%1,%2,%3,235);"
            "}")
            .arg(accent.red()).arg(accent.green()).arg(accent.blue()));
        m_currentTileIndicator->setGeometry(tiles[std::size_t(currentTile)].rect);
        m_currentTileIndicator->show();
        m_currentTileIndicator->lower();
    }
}

void RenderWidget::paintTileCaptions(QImage &image) const
{
    if (!m_doc || !m_renderSettings.showGridCaptions || m_viewMode != ViewMode::Scene3D)
        return;
    const std::vector<ViewTile> tiles = viewTiles(image.size());
    if (tiles.size() < 2)
        return;

    // Sized as they are on screen, scaled by how much larger than the window the image is,
    // so a snapshot reads like the view it was taken from. A headless context has no real
    // window to compare with. A snapshot of many layers can have tiles smaller than the ones
    // on screen, and there the captions shrink with them rather than disappear: unlike the
    // screen, where a smaller tile can be had by resizing, a snapshot's caption is the only
    // thing that says which layer is which.
    const double windowWidth = width() > 1 ? double(width()) : 1000.0;
    int minTileWidth = image.width(), minTileHeight = image.height();
    for (const ViewTile &tile : tiles) {
        minTileWidth = qMin(minTileWidth, tile.rect.width());
        minTileHeight = qMin(minTileHeight, tile.rect.height());
    }
    const double scale = qMin(double(image.width()) / windowWidth,
                              qMin(minTileWidth / double(kCaptionNaturalTileWidth),
                                   minTileHeight / double(kCaptionNaturalTileHeight)));
    QFont font = this->font();
    const int pixelSize = qRound(QFontInfo(font).pixelSize() * scale);
    // Too small to read is worse than absent -- a history thumbnail of a grid, say.
    if (pixelSize < 7)
        return;
    font.setPixelSize(pixelSize);
    const QFontMetrics metrics(font);

    const qreal dpr = image.devicePixelRatio();
    image.setDevicePixelRatio(1.0);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(font);
    const int currentMeshIndex = m_doc->currentMeshIndex();
    for (const ViewTile &tile : tiles) {
        if (tile.meshIndex < 0 || tile.meshIndex >= m_doc->meshCount())
            continue;
        const QString text = captionText(
            m_doc->mesh(tile.meshIndex).name, tile.rect.width(), metrics, scale);
        const CaptionColors colors = captionColors(
            tile.meshIndex == currentMeshIndex, m_renderSettings.currentMeshOutlineColor);
        const double border = qMax(1.0, kCaptionBorder * scale);
        const double width = metrics.horizontalAdvance(text) + 2 * (kCaptionPaddingX + kCaptionBorder) * scale;
        const double height = metrics.height() + 2 * (kCaptionPaddingY + kCaptionBorder) * scale;
        const QRectF box(tile.rect.x() + (tile.rect.width() - width) / 2,
                         tile.rect.bottom() - height - kCaptionMargin * scale + 1,
                         width, height);
        painter.setPen(QPen(colors.border, border));
        painter.setBrush(colors.fill);
        painter.drawRoundedRect(box.adjusted(border / 2, border / 2, -border / 2, -border / 2),
                                kCaptionRadius * scale, kCaptionRadius * scale);
        painter.setPen(colors.text);
        painter.drawText(box, Qt::AlignCenter, text);
    }
    painter.end();
    image.setDevicePixelRatio(dpr);
}

void RenderWidget::layoutOverlayButtons()
{
    constexpr int kOverlayMargin = 8;
    // The histogram gets a dedicated strip on the right instead of floating -- the right, so
    // that opening it leaves the pass bar's buttons where they are -- and what anchors to
    // the right edge of the 3D content, not of the widget, ends this many pixels further left;
    // what is centred is centred on the content.
    const int contentRight = width() - (wantsQualityHistogramPanel() ? qualityHistogramPanelWidth() : 0);
    const int maxOverlayWidth = qMax(120, contentRight - 2 * kOverlayMargin);

    if (m_overlayPanel) {
        m_overlayPanel->setMaximumWidth(maxOverlayWidth);
        m_overlayPanel->adjustSize();
        m_overlayPanel->move(kOverlayMargin, kOverlayMargin);
        m_overlayPanel->raise();
    }

    // At the widget's right edge, which is the strip's when it has one; in the UV and raster
    // views, which keep no strip, it floats there.
    if (m_qualityHistogramOverlayLabel) {
        if (m_qualityHistogramOverlayLabel->isVisible()) {
            m_qualityHistogramOverlayLabel->adjustSize();
            m_qualityHistogramOverlayLabel->move(
                width() - m_qualityHistogramOverlayLabel->width() - kOverlayMargin, kOverlayMargin);
            m_qualityHistogramOverlayLabel->raise();
        }
    }

    if (m_helpOverlayLabel && m_helpOverlayVisible) {
        const int helpWidth = std::clamp(width() - 2 * kOverlayMargin, 260, 460);
        m_helpOverlayLabel->setFixedWidth(helpWidth);
        m_helpOverlayLabel->adjustSize();
        const int x = (width() - m_helpOverlayLabel->width()) / 2;
        const int y = std::max(
            kOverlayMargin,
            (height() - m_helpOverlayLabel->height()) / 2);
        m_helpOverlayLabel->move(x, y);
        m_helpOverlayLabel->raise();
    }

    if (m_interactionStatusOverlayLabel && m_interactionStatusOverlayLabel->isVisible()) {
        m_interactionStatusOverlayLabel->adjustSize();
        const int x = (contentRight - m_interactionStatusOverlayLabel->width()) / 2;
        const int y = kOverlayMargin + 8;
        m_interactionStatusOverlayLabel->move(x, y);
        m_interactionStatusOverlayLabel->raise();
    }

    if (m_toolStrip && m_toolStrip->isVisible()) {
        m_toolStrip->fitWidth(maxOverlayWidth);
        // Centred under the 3D content, and above the texture chooser of the UV view, which
        // takes the bottom centre itself.
        int bottom = height() - kOverlayMargin;
        if (m_uvTextureGroupList && m_uvTextureGroupList->isVisible())
            bottom -= m_uvTextureGroupList->height() + kOverlayMargin;
        const int x = (contentRight - m_toolStrip->width()) / 2;
        m_toolStrip->move(std::max(kOverlayMargin, x), bottom - m_toolStrip->height());
        m_toolStrip->raise();
    }

    // The gizmo takes the top-right corner, so everything else on that side
    // starts below it rather than underneath it.
    int rightColumnTop = kOverlayMargin;
    // Bottom left, clear of the tool strip in the bottom centre.
    if (m_lightGizmo)
        m_lightGizmo->move(kOverlayMargin, height() - m_lightGizmo->height() - kOverlayMargin);

    if (m_axisGizmo) {
        // Position on the intended visibility, not isVisible(): before the view
        // is first shown isVisible() is still false, so gating on it left the
        // gizmo parked at its construction position in the top-left corner.
        const bool gizmoVisible =
            (m_viewMode == ViewMode::Scene3D) && m_renderSettings.showAxisGizmo;
        m_axisGizmo->setVisible(gizmoVisible);
        if (gizmoVisible) {
            const int x = contentRight - m_axisGizmo->width() - kOverlayMargin;
            m_axisGizmo->move(qMax(kOverlayMargin, x), kOverlayMargin);
            m_axisGizmo->raise();
            rightColumnTop = m_axisGizmo->y() + m_axisGizmo->height() + kOverlayMargin;
        }
    }

    if (m_decoratorInfoOverlayLabel && m_decoratorInfoOverlayLabel->isVisible()) {
        m_decoratorInfoOverlayLabel->adjustSize();
        const int x = contentRight - m_decoratorInfoOverlayLabel->width() - kOverlayMargin;
        m_decoratorInfoOverlayLabel->move(qMax(kOverlayMargin, x), rightColumnTop);
        m_decoratorInfoOverlayLabel->raise();
    }
    layoutUvTextureGroupUi();
    updateTileOverlays();
}

void RenderWidget::showLightGizmo()
{
    if (m_environmentDragActive) {
        // Computed on first use and kept by the registry; normally already there, as the PBR
        // fill that makes the drag turn the environment needed it to be drawn.
        EnvironmentRegistry &registry = EnvironmentRegistry::instance();
        const QString id = registry.resolve(m_renderSettings.environmentId);
        const std::shared_ptr<const EnvironmentLighting> lighting =
            id.isEmpty() ? nullptr : registry.lighting(id);
        m_lightGizmo->setEnvironment(lighting.get(), viewToEnvironment(m_trackball.viewMatrix()),
                                     std::exp2(m_renderSettings.environmentExposure));
        return;
    }
    m_lightGizmo->setLight(m_lightRotation.rotatedVector(QVector3D(0.0f, 0.0f, 1.0f)),
                           renderModeForMesh(m_doc ? m_doc->currentMeshIndex() : -1).fillBackLighting);
}

QQuaternion RenderWidget::lightDragRotation(const QPointF &delta) const
{
    const float r = float(qMin(qMax(1, width()), qMax(1, height()))) * 0.5f;
    // The axis is perpendicular to the delta, in view space (y up, so the pixel dy changes
    // sign): what is turned follows the cursor, as the trackball turns the model under it.
    QVector3D axis(float(delta.y()) / r, float(delta.x()) / r, 0.0f);
    const float angle = axis.length() * 90.0f; // degrees
    if (angle <= 1e-5f)
        return QQuaternion();
    return QQuaternion::fromAxisAndAngle(axis.normalized(), angle);
}

bool RenderWidget::lightDragTurnsEnvironment(Qt::KeyboardModifiers modifiers) const
{
    const bool pbr = m_doc
        && renderModeForMesh(m_doc->currentMeshIndex()).fillMaterial == FillMaterial::Pbr;
    return pbr != bool(modifiers & Qt::AltModifier);
}

// The gizmo drag is fed through the same ViewTrackball arcball as a viewport
// drag, but with the gizmo rect standing in for the viewport. That reuses the
// navigation model exactly - no second rotation implementation to keep in sync -
// and the smaller square is what gives the gizmo its faster, more direct feel.
// Synthetic events are the price of ViewTrackball taking QMouseEvent.
void RenderWidget::beginGizmoOrbit(const QPointF &pos)
{
    if (!m_axisGizmo)
        return;
    emit viewActivated(this);
    cancelCenterAnimation();
    cancelCameraAnimation();
    const QMouseEvent ev(
        QEvent::MouseButtonPress, pos, pos, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    m_trackball.mousePress(&ev, m_axisGizmo->size());
}

void RenderWidget::updateGizmoOrbit(const QPointF &pos)
{
    if (!m_axisGizmo)
        return;
    const QMouseEvent ev(
        QEvent::MouseMove, pos, pos, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    if (m_trackball.mouseMove(&ev, m_axisGizmo->size())) {
        updateBoundingBoxCornersOverlay();
        update();
    }
}

void RenderWidget::endGizmoOrbit()
{
    const QMouseEvent ev(
        QEvent::MouseButtonRelease,
        QPointF(),
        QPointF(),
        Qt::LeftButton,
        Qt::NoButton,
        Qt::NoModifier);
    m_trackball.mouseRelease(&ev);
}

void RenderWidget::snapCameraToAxis(const QVector3D &axis)
{
    if (m_viewMode != ViewMode::Scene3D)
        return;
    emit viewActivated(this);
    const ViewTrackball::State st = m_trackball.state();

    // Derive the target on a copy so the look-at math stays in one place;
    // setFromLookAt keeps radius, so framing and clip planes are untouched and
    // only the viewing direction changes.
    ViewTrackball target = m_trackball;
    target.setFromLookAt(st.center + axis * st.distance, st.center, st.fovYDeg);
    const QQuaternion targetRotation = target.state().rotation;
    if (qFuzzyCompare(st.rotation, targetRotation))
        return;

    ViewTrackball::State targetState = st;
    targetState.rotation = targetRotation;
    startCameraAnimation(targetState, false, 220);
    updateBoundingBoxCornersOverlay();
}

void RenderWidget::setHelpOverlayVisible(bool visible)
{
    if (m_helpOverlayVisible == visible)
        return;
    m_helpOverlayVisible = visible;
    if (m_helpOverlayLabel) {
        m_helpOverlayLabel->setVisible(visible);
        if (visible)
            m_helpOverlayLabel->setText(quickHelpOverlayHtml());
    }
    layoutOverlayButtons();
    update();
}

void RenderWidget::setProjection(Projection projection)
{
    if (m_viewMode != ViewMode::Scene3D)
        return;
    if (m_trackball.projection() != projection) {
        cancelCenterAnimation();
        m_trackball.setProjection(projection);
        update();
    }
    showInteractionStatusOverlay(projection == Projection::Orthographic
                                     ? tr("Orthographic projection")
                                     : tr("Perspective projection"));
}

void RenderWidget::emitCameraStateChangedIfNeeded()
{
    if (m_viewMode != ViewMode::Scene3D)
        return;
    const ViewTrackball::State current = m_trackball.state();
    if (m_lastBroadcastTrackballStateValid
        && fuzzyStateEqual(current, m_lastBroadcastTrackballState)
        && qFuzzyCompare(m_lightRotation, m_lastBroadcastLightRotation)) {
        return;
    }
    m_lastBroadcastTrackballState = current;
    m_lastBroadcastLightRotation = m_lightRotation;
    m_lastBroadcastTrackballStateValid = true;
    emit cameraStateChanged(this);
}

void RenderWidget::showInteractionStatusOverlay(const QString &text, bool persistent)
{
    if (!m_interactionStatusOverlayLabel || text.isEmpty())
        return;
    m_interactionStatusOverlayLabel->setText(text);
    m_interactionStatusOverlayLabel->show();
    layoutOverlayButtons();
    if (m_interactionStatusOverlayTimer && persistent)
        m_interactionStatusOverlayTimer->stop();
    else if (m_interactionStatusOverlayTimer)
        m_interactionStatusOverlayTimer->start(1200);
}

void RenderWidget::updateBoundingBoxCornersOverlay()
{
    if (!m_bboxMinCornerOverlayLabel || !m_bboxMaxCornerOverlayLabel
        || !m_bboxDimXOverlayLabel || !m_bboxDimYOverlayLabel || !m_bboxDimZOverlayLabel)
        return;

    const bool showCorners = m_renderSettings.showBoundingBoxCorners;
    const bool showDimensions = m_renderSettings.showBoundingBoxDimensions;
    bool anyBBoxEnabled = false;
    for (int i = 0; i < m_doc->meshCount(); ++i) {
        if (!meshVisible(i))
            continue;
        if (renderModeForMesh(i).showBoundingBox) {
            anyBBoxEnabled = true;
            break;
        }
    }
    if (!anyBBoxEnabled || (!showCorners && !showDimensions)) {
        m_bboxOverlayCornersValid = false;
        m_bboxMinCornerOverlayLabel->hide();
        m_bboxMaxCornerOverlayLabel->hide();
        m_bboxDimXOverlayLabel->hide();
        m_bboxDimYOverlayLabel->hide();
        m_bboxDimZOverlayLabel->hide();
        return;
    }

    QVector3D minCorner;
    QVector3D maxCorner;
    if (!computeWorldSceneBBox(minCorner, maxCorner, true)) {
        m_bboxOverlayCornersValid = false;
        m_bboxMinCornerOverlayLabel->hide();
        m_bboxMaxCornerOverlayLabel->hide();
        m_bboxDimXOverlayLabel->hide();
        m_bboxDimYOverlayLabel->hide();
        m_bboxDimZOverlayLabel->hide();
        return;
    }

    m_bboxOverlayCornersValid = true;
    m_bboxOverlayMinCorner = minCorner;
    m_bboxOverlayMaxCorner = maxCorner;

    if (showCorners) {
        const QString minText = tr("min (%1, %2, %3)")
                                    .arg(minCorner.x(), 0, 'f', 6)
                                    .arg(minCorner.y(), 0, 'f', 6)
                                    .arg(minCorner.z(), 0, 'f', 6);
        const QString maxText = tr("max (%1, %2, %3)")
                                    .arg(maxCorner.x(), 0, 'f', 6)
                                    .arg(maxCorner.y(), 0, 'f', 6)
                                    .arg(maxCorner.z(), 0, 'f', 6);
        if (m_bboxMinCornerOverlayLabel->text() != minText)
            m_bboxMinCornerOverlayLabel->setText(minText);
        if (m_bboxMaxCornerOverlayLabel->text() != maxText)
            m_bboxMaxCornerOverlayLabel->setText(maxText);
        m_bboxMinCornerOverlayLabel->show();
        m_bboxMaxCornerOverlayLabel->show();
    } else {
        m_bboxMinCornerOverlayLabel->hide();
        m_bboxMaxCornerOverlayLabel->hide();
    }

    if (showDimensions) {
        const QVector3D size = maxCorner - minCorner;
        const QString xText = tr("X: %1").arg(size.x(), 0, 'f', 6);
        const QString yText = tr("Y: %1").arg(size.y(), 0, 'f', 6);
        const QString zText = tr("Z: %1").arg(size.z(), 0, 'f', 6);
        if (m_bboxDimXOverlayLabel->text() != xText)
            m_bboxDimXOverlayLabel->setText(xText);
        if (m_bboxDimYOverlayLabel->text() != yText)
            m_bboxDimYOverlayLabel->setText(yText);
        if (m_bboxDimZOverlayLabel->text() != zText)
            m_bboxDimZOverlayLabel->setText(zText);
        m_bboxDimXOverlayLabel->show();
        m_bboxDimYOverlayLabel->show();
        m_bboxDimZOverlayLabel->show();
    } else {
        m_bboxDimXOverlayLabel->hide();
        m_bboxDimYOverlayLabel->hide();
        m_bboxDimZOverlayLabel->hide();
    }
}

void RenderWidget::updateBoundingBoxCornersOverlayPlacement(
    const QMatrix4x4 &mvp,
    const QMatrix4x4 &view,
    const QRect &viewportRect)
{
    if (!m_bboxOverlayCornersValid
        || !m_bboxMinCornerOverlayLabel
        || !m_bboxMaxCornerOverlayLabel
        || !m_bboxDimXOverlayLabel
        || !m_bboxDimYOverlayLabel
        || !m_bboxDimZOverlayLabel)
        return;

    const auto projectToScreen = [this, &mvp, &viewportRect](const QVector3D &world, QPoint &screenPos) -> bool {
        const QVector4D clip = mvp * QVector4D(world, 1.0f);
        if (clip.w() <= 1e-6f)
            return false;
        const QVector3D ndc = clip.toVector3DAffine();
        // NDC spans the tile, not the target, so the tile's own origin comes back in here.
        const float px =
            float(viewportRect.x()) + (ndc.x() * 0.5f + 0.5f) * float(viewportRect.width());
        const float py =
            float(viewportRect.y()) + (1.0f - (ndc.y() * 0.5f + 0.5f)) * float(viewportRect.height());

        // QRhi renders in physical pixels, QWidget overlays are in logical pixels.
        const float dpr = qMax(1.0, devicePixelRatioF());
        const float x = px / dpr;
        const float y = py / dpr;
        screenPos = QPoint(int(std::round(x)), int(std::round(y)));
        return true;
    };

    auto placeLabel = [this, &projectToScreen](QLabel *label, const QVector3D &corner, const QPoint &offset) {
        QPoint screenPos;
        if (!projectToScreen(corner, screenPos)) {
            label->hide();
            return;
        }
        label->adjustSize();
        QPoint targetPos = screenPos + offset;
        const int maxX = qMax(0, width() - label->width());
        const int maxY = qMax(0, height() - label->height());
        targetPos.setX(std::clamp(targetPos.x(), 0, maxX));
        targetPos.setY(std::clamp(targetPos.y(), 0, maxY));
        label->move(targetPos);
        label->show();
        label->raise();
    };

    if (m_bboxMinCornerOverlayLabel->isVisible())
        placeLabel(m_bboxMinCornerOverlayLabel, m_bboxOverlayMinCorner, QPoint(8, 8));
    if (m_bboxMaxCornerOverlayLabel->isVisible())
        placeLabel(m_bboxMaxCornerOverlayLabel, m_bboxOverlayMaxCorner, QPoint(8, -22));

    if (!m_bboxDimXOverlayLabel->isVisible()
        && !m_bboxDimYOverlayLabel->isVisible()
        && !m_bboxDimZOverlayLabel->isVisible()) {
        return;
    }

    bool okInv = false;
    const QMatrix4x4 invView = view.inverted(&okInv);
    if (!okInv) {
        m_bboxDimXOverlayLabel->hide();
        m_bboxDimYOverlayLabel->hide();
        m_bboxDimZOverlayLabel->hide();
        return;
    }
    const QVector3D cameraPos = (invView * QVector4D(0.0f, 0.0f, 0.0f, 1.0f)).toVector3D();

    const QVector3D mn = m_bboxOverlayMinCorner;
    const QVector3D mx = m_bboxOverlayMaxCorner;

    auto closestAxisEdgeMidpoint = [&cameraPos, &mn, &mx](int axis) {
        QVector3D bestMid;
        float bestDist2 = std::numeric_limits<float>::max();
        auto test = [&](const QVector3D &a, const QVector3D &b) {
            const QVector3D mid = (a + b) * 0.5f;
            const float dist2 = (mid - cameraPos).lengthSquared();
            if (dist2 < bestDist2) {
                bestDist2 = dist2;
                bestMid = mid;
            }
        };

        if (axis == 0) { // X
            test(QVector3D(mn.x(), mn.y(), mn.z()), QVector3D(mx.x(), mn.y(), mn.z()));
            test(QVector3D(mn.x(), mx.y(), mn.z()), QVector3D(mx.x(), mx.y(), mn.z()));
            test(QVector3D(mn.x(), mn.y(), mx.z()), QVector3D(mx.x(), mn.y(), mx.z()));
            test(QVector3D(mn.x(), mx.y(), mx.z()), QVector3D(mx.x(), mx.y(), mx.z()));
        } else if (axis == 1) { // Y
            test(QVector3D(mn.x(), mn.y(), mn.z()), QVector3D(mn.x(), mx.y(), mn.z()));
            test(QVector3D(mx.x(), mn.y(), mn.z()), QVector3D(mx.x(), mx.y(), mn.z()));
            test(QVector3D(mn.x(), mn.y(), mx.z()), QVector3D(mn.x(), mx.y(), mx.z()));
            test(QVector3D(mx.x(), mn.y(), mx.z()), QVector3D(mx.x(), mx.y(), mx.z()));
        } else { // Z
            test(QVector3D(mn.x(), mn.y(), mn.z()), QVector3D(mn.x(), mn.y(), mx.z()));
            test(QVector3D(mx.x(), mn.y(), mn.z()), QVector3D(mx.x(), mn.y(), mx.z()));
            test(QVector3D(mn.x(), mx.y(), mn.z()), QVector3D(mn.x(), mx.y(), mx.z()));
            test(QVector3D(mx.x(), mx.y(), mn.z()), QVector3D(mx.x(), mx.y(), mx.z()));
        }
        return bestMid;
    };

    if (m_bboxDimXOverlayLabel->isVisible())
        placeLabel(m_bboxDimXOverlayLabel, closestAxisEdgeMidpoint(0), QPoint(8, -16));
    if (m_bboxDimYOverlayLabel->isVisible())
        placeLabel(m_bboxDimYOverlayLabel, closestAxisEdgeMidpoint(1), QPoint(8, 8));
    if (m_bboxDimZOverlayLabel->isVisible())
        placeLabel(m_bboxDimZOverlayLabel, closestAxisEdgeMidpoint(2), QPoint(-50, -4));
}

RenderWidget::DecoratorCounts RenderWidget::computeDecoratorCounts(int meshIndex)
{
    DecoratorCounts c;
    Document::MeshEntry &entry = m_doc->mesh(meshIndex);
    c.meshId = entry.meshId;
    c.geometryRevision = entry.geometryRevision;
    VCGMesh &m = entry.mesh;
    if (m.FN() <= 0) {
        c.valid = true;
        return c;
    }
    c.hasTexCoords = (entry.ioMask
        & (vcg::tri::io::Mask::IOM_WEDGTEXCOORD | vcg::tri::io::Mask::IOM_VERTTEXCOORD)) != 0;

    // The vcglib topology helpers use flags/selection as scratch, so snapshot and
    // restore the user's selection around the computation.
    std::vector<bool> savedV(m.vert.size());
    std::vector<bool> savedF(m.face.size());
    for (size_t i = 0; i < m.vert.size(); ++i)
        savedV[i] = !m.vert[i].IsD() && m.vert[i].IsS();
    for (size_t i = 0; i < m.face.size(); ++i)
        savedF[i] = !m.face[i].IsD() && m.face[i].IsS();

    auto countBorderEdges = [&]() {
        int n = 0;
        for (const VCGFace &f : m.face) {
            if (f.IsD())
                continue;
            for (int e = 0; e < 3; ++e)
                if (vcg::face::IsBorder(f, e))
                    ++n;
        }
        return n;
    };

    // This feeds an overlay, so a library refusing a mesh (vcglib's Require* and MeshAssert
    // checks throw) must cost it some numbers, not the application: a throw from here would
    // cross the event loop and abort.
    try {
        VCGMeshFFAdjScope ffScope(m);
        vcg::tri::UpdateTopology<VCGMesh>::FaceFace(m);
        vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(m);
        const int geometricBorder = countBorderEdges(); // each border edge on 1 face
        c.boundaryEdges = geometricBorder;
        c.nonManifoldEdges = vcg::tri::Clean<VCGMesh>::CountNonManifoldEdgeFF(m, false);
        c.nonManifoldVertices = vcg::tri::Clean<VCGMesh>::CountNonManifoldVertexFF(m);
        // -1 when a non-manifold edge touches the boundary and the loops are not well defined.
        c.boundaryLoops = vcg::tri::Clean<VCGMesh>::CountHoles(m);

        if (c.hasTexCoords) {
            // Re-derive adjacency from texture coords: seam edges become borders
            // (on both incident faces), so they are counted twice on top of the
            // real geometric borders. Islands = connected components in tex space.
            // Only per-wedge UVs can hold a seam: per-vertex ones cannot without splitting
            // the vertex, which the plain adjacency above already cuts. FaceFaceFromTexCoord
            // also throws on a mesh without wedges, so it is kept to the meshes that have them.
            if ((entry.ioMask & vcg::tri::io::Mask::IOM_WEDGTEXCOORD)
                && m.face.IsWedgeTexCoordEnabled()) {
                vcg::tri::UpdateTopology<VCGMesh>::FaceFaceFromTexCoord(m);
                vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(m);
            }
            const int texBorder = countBorderEdges();
            c.seamEdges = std::max(0, (texBorder - geometricBorder) / 2);
            std::vector<std::pair<int, VCGFace *>> components;
            c.textureIslands = vcg::tri::Clean<VCGMesh>::ConnectedComponents(m, components);
        }
    } catch (const std::exception &e) {
        m_doc->writeLog(
            tr("Topology counts for '%1' are incomplete: %2").arg(entry.name, QString::fromUtf8(e.what())),
            Document::LogSource::Application,
            Document::LogLevel::Warning);
    }

    for (size_t i = 0; i < m.vert.size(); ++i) {
        if (m.vert[i].IsD())
            continue;
        if (savedV[i]) m.vert[i].SetS(); else m.vert[i].ClearS();
    }
    for (size_t i = 0; i < m.face.size(); ++i) {
        if (m.face[i].IsD())
            continue;
        if (savedF[i]) m.face[i].SetS(); else m.face[i].ClearS();
    }
    c.valid = true;
    return c;
}

void RenderWidget::updateDecoratorInfoOverlay()
{
    if (!m_decoratorInfoOverlayLabel)
        return;
    auto hide = [this]() { m_decoratorInfoOverlayLabel->hide(); };

    if (!m_renderSettings.showDecoratorInfo || !m_doc || m_viewMode != ViewMode::Scene3D) {
        hide();
        return;
    }
    const int mi = m_doc->currentMeshIndex();
    if (mi < 0 || mi >= m_doc->meshCount()) {
        hide();
        return;
    }

    const PerMeshRenderSettings ms = renderModeForMesh(mi);
    // The panel describes what the boundary decorator draws, so it goes with it. The four
    // flags below are the decorator page's own state and stay set while the pass is off.
    if (!ms.decoratorBoundary) {
        hide();
        return;
    }
    const bool wantBoundary = ms.decoratorBoundaryEdges;
    const bool wantSeams = ms.decoratorTextureSeams;
    const bool wantNmEdges = ms.decoratorNonManifoldEdges;
    const bool wantNmVerts = ms.decoratorNonManifoldVertices;
    if (!wantBoundary && !wantSeams && !wantNmEdges && !wantNmVerts) {
        hide();
        return;
    }

    // Counts depend only on geometry, so cache them per (mesh, geometryRevision).
    const Document::MeshEntry &entry = m_doc->mesh(mi);
    if (!m_decoratorCounts.valid
        || m_decoratorCounts.meshId != entry.meshId
        || m_decoratorCounts.geometryRevision != entry.geometryRevision) {
        m_decoratorCounts = computeDecoratorCounts(mi);
    }
    const DecoratorCounts &c = m_decoratorCounts;

    QStringList lines;
    if (wantBoundary)
        lines << (c.boundaryLoops >= 0
                      ? tr("Boundary: %1 edges, %2 loops").arg(c.boundaryEdges).arg(c.boundaryLoops)
                      : tr("Boundary: %1 edges, loops undefined (non-manifold boundary)").arg(c.boundaryEdges));
    if (wantSeams && c.hasTexCoords)
        lines << tr("Texture: %1 seam edges, %2 islands").arg(c.seamEdges).arg(c.textureIslands);
    if (wantNmEdges)
        lines << tr("Non-manifold edges: %1").arg(c.nonManifoldEdges);
    if (wantNmVerts)
        lines << tr("Non-manifold vertices: %1").arg(c.nonManifoldVertices);

    if (lines.isEmpty()) { // e.g. only seams enabled but no texture coords
        hide();
        return;
    }
    m_decoratorInfoOverlayLabel->setText(lines.join(QChar('\n')));
    m_decoratorInfoOverlayLabel->show();
    layoutOverlayButtons();
}

void RenderWidget::syncFixedRangeToScalarName()
{
    if (!m_doc)
        return;
    const int meshIndex = m_doc->currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= m_doc->meshCount())
        return;
    const Document::MeshEntry &entry = m_doc->mesh(meshIndex);
    const QString name = qualityScalarName(
        entry, histogramQualityElement(entry, m_renderSettings.qualityHistogramSource));
    // No scalar shown: whatever is fixed stays with the last one that was.
    if (name.isEmpty() || name == m_fixedRangeScalarName)
        return;
    const QString previous = std::exchange(m_fixedRangeScalarName, name);
    // The first scalar seen takes the range as the settings have it, from a project or the
    // preferences: there is nothing it could have been set for before.
    if (previous.isEmpty())
        return;
    m_fixedRangesByScalar[previous] = { m_renderSettings.qualityHistogramFixedRange,
                                        m_renderSettings.qualityHistogramMin,
                                        m_renderSettings.qualityHistogramMax };
    RenderSettings next = m_renderSettings;
    const auto it = m_fixedRangesByScalar.find(name);
    next.qualityHistogramFixedRange = it != m_fixedRangesByScalar.end() && it->second.fixed;
    if (it != m_fixedRangesByScalar.end()) {
        next.qualityHistogramMin = it->second.minV;
        next.qualityHistogramMax = it->second.maxV;
    }
    if (next != m_renderSettings)
        setRenderSettings(next);
}

void RenderWidget::updateQualityHistogramOverlay()
{
    // Before anything reads the range, the histogram or not: the shaders map through it too.
    syncFixedRangeToScalarName();
    // Refresh the sibling decorator-info overlay on the same triggers.
    updateDecoratorInfoOverlay();
    if (!m_qualityHistogramOverlayLabel)
        return;

    auto hideOverlay = [this]() {
        if (m_qualityHistogramOverlayLabel)
            m_qualityHistogramOverlayLabel->hide();
    };

    if (!m_renderSettings.showQualityHistogram || !m_doc) {
        hideOverlay();
        return;
    }

    const int meshIndex = m_doc->currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= m_doc->meshCount()) {
        hideOverlay();
        return;
    }

    const auto &entry = m_doc->mesh(meshIndex);
    const QualityHistogramSource sourceSelection = m_renderSettings.qualityHistogramSource;
    const QualityElement element = histogramQualityElement(entry, sourceSelection);
    const int bins = std::clamp(m_renderSettings.qualityHistogramBins, 4, 512);
    const bool fixedRange = m_renderSettings.qualityHistogramFixedRange;
    const bool centerOnZero = m_renderSettings.qualityHistogramCenterOnZero;
    const float percentileCrop =
        std::clamp(m_renderSettings.qualityHistogramPercentileCrop, 0.0f, 0.5f);
    float fixedMin = m_renderSettings.qualityHistogramMin;
    float fixedMax = m_renderSettings.qualityHistogramMax;
    if (fixedMin > fixedMax)
        std::swap(fixedMin, fixedMax);
    const ColorMapRegistry &colorRegistry = ColorMapRegistry::instance();
    QString colorMapId = m_renderSettings.qualityHistogramColorMapId.trimmed().toLower();
    if (colorMapId.isEmpty() || !colorRegistry.hasMap(colorMapId))
        colorMapId = colorRegistry.fallbackMapId();
    const bool invertColorMap = m_renderSettings.qualityHistogramInvertColorMap;
    const ColorMapDefinition *colorMapDef = colorRegistry.definition(colorMapId);
    constexpr int kOverlayMargin = 8;
    // The histogram now owns its whole reserved strip -- top to bottom, independent of
    // whatever the pass-bar panel above happens to measure -- rather than matching that
    // panel's width and starting below it. It used to do both, which meant opening some
    // unrelated pass's settings (widening the panel) resized the histogram too.
    const int w = qualityHistogramPanelWidth() - 2 * kOverlayMargin;
    const int h = height() - 2 * kOverlayMargin;
    if (h < 72) {
        hideOverlay();
        return;
    }

    auto buildMessagePixmap = [w, h](const QString &line) {
        QPixmap pm(w, h);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.fillRect(pm.rect(), QColor(32, 32, 32, 150));
        p.setPen(QColor(90, 90, 90, 150));
        p.drawRoundedRect(pm.rect().adjusted(0, 0, -1, -1), 4, 4);
        p.setPen(QColor(230, 230, 230));
        p.drawText(
            QRect(10, 8, w - 20, h - 16),
            Qt::AlignHCenter | Qt::AlignVCenter | Qt::TextWordWrap,
            line);
        return pm;
    };

    if (element == QualityElement::None) {
        QString message = tr("No scalar in the current layer");
        QString tooltip = tr("The current layer has no per-vertex, per-face or per-edge scalar");
        if (sourceSelection == QualityHistogramSource::VertexQuality) {
            message = tr("No per-vertex scalar in the current layer");
            tooltip = tr("The source is Per-Vertex, but the current layer has no per-vertex scalar");
        } else if (sourceSelection == QualityHistogramSource::FaceQuality) {
            message = tr("No per-face scalar in the current layer");
            tooltip = tr("The source is Per-Face, but the current layer has no per-face scalar");
        } else if (sourceSelection == QualityHistogramSource::EdgeQuality) {
            message = tr("No per-edge scalar in the current layer");
            tooltip = tr("The source is Per-Edge, but the current layer has no per-edge scalar");
        }
        m_qualityHistogramOverlayLabel->setPixmap(buildMessagePixmap(message));
        m_qualityHistogramOverlayLabel->setToolTip(tooltip);
        m_qualityHistogramOverlayLabel->show();
        layoutOverlayButtons();
        return;
    }

    const bool cacheValid =
        m_qualityHistogram.valid
        && m_qualityHistogram.meshId == entry.meshId
        && m_qualityHistogram.geometryRevision == entry.geometryRevision
        && m_qualityHistogram.scalarRevision == entry.scalarRevision
        && m_qualityHistogram.bins == bins
        && m_qualityHistogram.sourceSelection == sourceSelection
        && m_qualityHistogram.fixedRange == fixedRange
        && m_qualityHistogram.centerOnZero == centerOnZero
        && m_qualityHistogram.percentileCrop == percentileCrop
        && m_qualityHistogram.fixedMin == fixedMin
        && m_qualityHistogram.fixedMax == fixedMax
        && m_qualityHistogram.colorMapId == colorMapId
        && m_qualityHistogram.invertColorMap == invertColorMap
        && m_qualityHistogram.element == element;

    if (!cacheValid) {
        m_qualityHistogram.valid = false;
        m_qualityHistogram.meshId = entry.meshId;
        m_qualityHistogram.geometryRevision = entry.geometryRevision;
        m_qualityHistogram.scalarRevision = entry.scalarRevision;
        m_qualityHistogram.bins = bins;
        m_qualityHistogram.sourceSelection = sourceSelection;
        m_qualityHistogram.fixedRange = fixedRange;
        m_qualityHistogram.centerOnZero = centerOnZero;
        m_qualityHistogram.percentileCrop = percentileCrop;
        m_qualityHistogram.fixedMin = fixedMin;
        m_qualityHistogram.fixedMax = fixedMax;
        m_qualityHistogram.colorMapId = colorMapId;
        m_qualityHistogram.invertColorMap = invertColorMap;
        m_qualityHistogram.element = element;
        m_qualityHistogram.counts.assign(size_t(bins), 0);
        m_qualityHistogram.sampleCount = 0;
        m_qualityHistogram.minQ = 0.0f;
        m_qualityHistogram.maxQ = 1.0f;

        std::vector<float> values = qualityValues(entry.mesh, element);
        values.erase(std::remove_if(values.begin(), values.end(),
                                    [](float q) { return !std::isfinite(q); }),
                     values.end());

        if (!values.empty()) {
            m_qualityHistogram.sampleCount = int(values.size());
            const RenderQualityRange histRange = qualityRange(meshIndex, element);
            m_qualityHistogram.minQ = histRange.minV;
            m_qualityHistogram.maxQ = histRange.maxV;
            for (float q : values) {
                const float t = normalizedRenderQuality(q, histRange);
                const int idx = std::clamp(int(t * bins), 0, bins - 1);
                m_qualityHistogram.counts[size_t(idx)] += 1;
            }
            m_qualityHistogram.valid = histRange.valid;
        }
    }

    if (!m_qualityHistogram.valid) {
        m_qualityHistogramOverlayLabel->setPixmap(buildMessagePixmap(tr("Scalar values are not finite")));
        m_qualityHistogramOverlayLabel->setToolTip(tr("Cannot build histogram for current mesh"));
        m_qualityHistogramOverlayLabel->show();
        layoutOverlayButtons();
        return;
    }

    QPixmap pm(w, h);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(pm.rect(), QColor(32, 32, 32, 150));
    p.setPen(QColor(90, 90, 90, 150));
    p.drawRoundedRect(pm.rect().adjusted(0, 0, -1, -1), 4, 4);

    QFont valueFont = p.font();
    valueFont.setPointSizeF(std::max(7.0, valueFont.pointSizeF() - 1.0));
    const QFontMetrics valueFm(valueFont);
    const float qMin = m_qualityHistogram.minQ;
    const float qMax = m_qualityHistogram.maxQ;
    const float qRange = qMax - qMin;

    // The scalar's name on top: with several per element, the bars alone do not say which.
    const QString scalarName = qualityScalarName(entry, m_qualityHistogram.element);
    int top = 8 + (scalarName.isEmpty() ? 0 : valueFm.height() + 4);
    int bottom = 10;
    if (h - top - bottom < 24) {
        top = 8;
        bottom = 8;
    }
    if (top > 8) {
        p.setFont(valueFont);
        p.setPen(QColor(225, 225, 225, 230));
        p.drawText(QRect(10, 6, w - 20, valueFm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   valueFm.elidedText(scalarName, Qt::ElideMiddle, w - 20));
    }

    const int targetTickCount = std::clamp((h - top - bottom) / (valueFm.height() + 2) + 1, 3, 14);
    NiceTickValues tickValues = buildNiceTickValues(double(qMin), double(qMax), targetTickCount);
    if (tickValues.values.empty())
        tickValues.values = {double(qMin), double(qMax)};
    const int interiorDecimals = std::clamp(decimalsForStep(tickValues.step), 0, 4);
    auto tickLabelText = [interiorDecimals, &tickValues](double value, int index) -> QString {
        const bool edge = (index == 0) || (index == int(tickValues.values.size()) - 1);
        if (edge)
            return QString::number(value, 'g', 8);
        return QString::number(value, 'f', interiorDecimals);
    };

    int valueColumnWidth = 28;
    for (int i = 0; i < int(tickValues.values.size()); ++i)
        valueColumnWidth = std::max(valueColumnWidth, valueFm.horizontalAdvance(tickLabelText(tickValues.values[size_t(i)], i)) + 6);
    valueColumnWidth = std::clamp(valueColumnWidth, 28, 96);
    const int tickLen = 4;
    const int colorBarWidth = 10;
    const int labelLeft = 10;
    const int colorBarLeft = labelLeft + valueColumnWidth + 4;
    const int left = colorBarLeft + colorBarWidth + 4 + tickLen + 4;
    const int right = 10;
    const QRect plotRect(left, top, w - left - right, h - top - bottom);
    if (plotRect.height() < 16 || plotRect.width() < 40) {
        hideOverlay();
        return;
    }
    const QRect colorBarRect(colorBarLeft, plotRect.top(), colorBarWidth, plotRect.height());
    const int maxCount = *std::max_element(
        m_qualityHistogram.counts.begin(), m_qualityHistogram.counts.end());
    const bool hasRange = std::abs(qRange) > 1e-20f;

    for (int yy = colorBarRect.top(); yy <= colorBarRect.bottom(); ++yy) {
        const float t = (colorBarRect.height() > 1)
            ? float(colorBarRect.bottom() - yy) / float(colorBarRect.height() - 1)
            : 0.0f;
        const float tc = invertColorMap ? (1.0f - t) : t;
        p.setPen(colorRegistry.sampleQColor(colorMapDef, tc, 0.92f));
        p.drawLine(colorBarRect.left(), yy, colorBarRect.right(), yy);
    }
    p.setPen(QColor(175, 175, 175, 180));
    p.drawRect(colorBarRect);

    p.setPen(QColor(175, 175, 175, 180));
    p.drawRect(plotRect);
    p.setPen(Qt::NoPen);
    for (int i = 0; i < bins; ++i) {
        // Horizontal bars: each bin occupies one row, low-quality bins at the bottom.
        const int y0 = plotRect.top()
            + int((double(bins - i - 1) * plotRect.height()) / double(bins));
        const int y1 = plotRect.top()
            + int((double(bins - i) * plotRect.height()) / double(bins));
        const int bh = std::max(1, y1 - y0 - 1);
        const int c = m_qualityHistogram.counts[size_t(i)];
        const int bw = (maxCount > 0)
            ? int((double(c) / double(maxCount)) * double(plotRect.width() - 2))
            : 0;
        if (bw <= 0)
            continue;
        const float qValue = hasRange
            ? (qMin + ((float(i) + 0.5f) / float(bins)) * qRange)
            : qMin;
        const float t = hasRange
            ? std::clamp((qValue - qMin) / qRange, 0.0f, 1.0f)
            : 0.5f;
        const float tc = invertColorMap ? (1.0f - t) : t;
        p.setBrush(colorRegistry.sampleQColor(colorMapDef, tc, 0.92f));
        p.drawRect(plotRect.left() + 1, y0 + 1, bw, bh);
    }

    p.setFont(valueFont);
    p.setPen(QColor(205, 205, 205, 210));
    const int totalTicks = int(tickValues.values.size());
    const int maxVisibleTicks =
        std::max(2, plotRect.height() / std::max(1, valueFm.height() + 2) + 1);
    int tickStride = 1;
    if (totalTicks > maxVisibleTicks) {
        tickStride = std::max(
            1,
            int(std::ceil(double(totalTicks - 1) / double(std::max(1, maxVisibleTicks - 1)))));
    }
    for (int i = 0; i < totalTicks; ++i) {
        const bool edge = (i == 0) || (i == totalTicks - 1);
        if (!edge && (i % tickStride) != 0)
            continue;
        double t = 0.0;
        if (hasRange) {
            t = (tickValues.values[size_t(i)] - double(qMin)) / double(qRange);
        } else if (tickValues.values.size() > 1) {
            t = double(i) / double(tickValues.values.size() - 1);
        }
        t = std::clamp(t, 0.0, 1.0);
        const int y = plotRect.bottom() - int(t * double(plotRect.height() - 1));
        p.drawLine(plotRect.left() - tickLen, y, plotRect.left() - 1, y);
        const QString qText = tickLabelText(tickValues.values[size_t(i)], i);
        p.drawText(
            QRect(labelLeft, y - valueFm.height() / 2, valueColumnWidth, valueFm.height()),
            Qt::AlignRight | Qt::AlignVCenter,
            qText);
    }

    const QString sourceName = m_qualityHistogram.element == QualityElement::Vertex ? tr("Per-vertex")
                             : m_qualityHistogram.element == QualityElement::Face   ? tr("Per-face")
                                                                                    : tr("Per-edge");
    m_qualityHistogramOverlayLabel->setPixmap(pm);
    m_qualityHistogramOverlayLabel->setToolTip(
        tr("%1 scalar '%2' distribution\nsamples: %3\nrange: [%4, %5]")
            .arg(sourceName, scalarName)
            .arg(m_qualityHistogram.sampleCount)
            .arg(m_qualityHistogram.minQ, 0, 'g', 8)
            .arg(m_qualityHistogram.maxQ, 0, 'g', 8));
    m_qualityHistogramOverlayLabel->show();
    layoutOverlayButtons();
}

void RenderWidget::applyClipPlaneToCurrentLayer()
{
    if (!m_doc)
        return;

    const int meshIndex = m_doc->currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= m_doc->meshCount()) {
        m_doc->writeLog(
            tr("Cannot trim by the clipping plane: no current layer selected."),
            Document::LogSource::Application, Document::LogLevel::Error);
        return;
    }
    if (m_frameClipPlane.isNull()) {
        m_doc->writeLog(
            tr("Cannot trim by the clipping plane: it is not cutting anything."),
            Document::LogSource::Application, Document::LogLevel::Error);
        return;
    }

    // The resolved plane, handed over as a normal measured from the origin rather than by
    // copying the settings across: the view measures its offset in diagonals of the whole
    // visible scene while the filter measures a distance against one layer's bounding box,
    // so the same numbers would mean different planes as soon as there is more than one
    // layer. A normal measured from the origin says exactly one thing -- but the filters
    // work in the layer's own coordinates, so it is the plane as that layer's vertices see
    // it, the one its shaders clip with, and not the world plane: with the layer moved the
    // two are different planes.
    const QVector4D plane = localClipPlaneFor(meshIndex);
    MeshFilterParameterValues params;
    params.insert(QStringLiteral("planeNormal"), plane.toVector3D());
    params.insert(QStringLiteral("relativeTo"), QStringLiteral("origin"));
    params.insert(QStringLiteral("planeOffset"), double(-plane.w()));
    // The normal already carries the flip.
    params.insert(QStringLiteral("flip"), false);

    // A layer of bare points is trimmed by dropping the points behind the plane; anything
    // with faces or edges is cut along it.
    const VCGMesh &layer = m_doc->mesh(meshIndex).mesh;
    const bool pointCloud = layer.VN() > 0 && layer.FN() == 0 && layer.EN() == 0;
    QString filterKey;
    QString label;
    if (pointCloud) {
        filterKey = QStringLiteral("meshlab2.filter.meshing::trim_point_cloud_by_plane");
        label = tr("Trim Point Cloud by Plane");
    } else {
        // Whether the cut is closed follows what the viewport is showing: a solid cut on
        // screen becomes a closed cut in the geometry.
        params.insert(QStringLiteral("closeCut"), m_renderSettings.clipPlaneSolidCut);
        filterKey = QStringLiteral("meshlab2.filter.meshing::trim_surface_by_plane");
        label = tr("Trim Surface by Plane");
    }
    m_doc->beginFilterProgress(label);
    const MeshFilterRunResult result = m_doc->runFilter(filterKey, params);

    if (!result.success) {
        const QString errorText = result.errorMessage.trimmed().isEmpty()
            ? tr("Unknown filter error")
            : result.errorMessage.trimmed();
        const QString msg = tr("Filter failed: %1").arg(errorText);
        m_doc->finishFilterProgress(false, msg);
        m_doc->writeLog(msg, Document::LogSource::Application, Document::LogLevel::Error);
        return;
    }

    // The cut is in the geometry now, so keeping the view plane on would show the same
    // picture for a different reason -- and hide from the user that anything happened.
    RenderSettings next = m_renderSettings;
    next.clipPlaneEnabled = false;
    setRenderSettings(next);

    QString status = tr("Trimmed the current layer along the clipping plane");
    if (!result.infoMessages.isEmpty())
        status = result.infoMessages.front();
    m_doc->finishFilterProgress(true, status);
    showInteractionStatusOverlay(
        tr("Trimmed the current layer; the clipping plane is now off"));
    update();
}

RenderQualityRange RenderWidget::qualityRange(int meshIndex, QualityElement element) const
{
    if (m_renderSettings.qualityHistogramFixedRange) {
        const RenderQualityRange fixed = fixedRenderQualityRange(
            m_renderSettings.qualityHistogramMin, m_renderSettings.qualityHistogramMax);
        if (fixed.valid)
            return fixed;
    }
    return sampledQualityRange(meshIndex, element);
}

RenderQualityRange RenderWidget::sampledQualityRange(int meshIndex, QualityElement element) const
{
    if (!m_doc || meshIndex < 0 || meshIndex >= m_doc->meshCount())
        return {};
    const Document::MeshEntry &entry = m_doc->mesh(meshIndex);
    if (!hasQuality(entry, element))
        return {};

    const bool centerOnZero = m_renderSettings.qualityHistogramCenterOnZero;
    const float crop = std::clamp(m_renderSettings.qualityHistogramPercentileCrop, 0.0f, 0.5f);
    SampledQualityRange &cached = m_sampledQualityRanges[{ entry.meshId, element }];
    if (cached.valid && cached.geometryRevision == entry.geometryRevision
        && cached.scalarRevision == entry.scalarRevision && cached.centerOnZero == centerOnZero && cached.percentileCrop == crop)
        return cached.range;

    std::vector<float> values = qualityValues(entry.mesh, element);
    cached = { true, entry.geometryRevision, entry.scalarRevision, centerOnZero, crop,
               sampledRenderQualityRange(std::move(values), centerOnZero, crop) };
    return cached.range;
}

RenderWidget::QualityMapping RenderWidget::qualityMapping(
    int meshIndex, const PerMeshRenderSettings &settings) const
{
    // t = clamp(q * scale + offset): a range too narrow to divide by, or none, maps every
    // value to the middle of the color map, as normalizedRenderQuality does.
    const auto mapping = [](const RenderQualityRange &range) {
        const float span = range.maxV - range.minV;
        if (!range.valid || std::abs(span) <= 1e-12f)
            return std::pair<float, float>(0.0f, 0.5f);
        return std::pair<float, float>(1.0f / span, -range.minV / span);
    };
    const int fillVariant = fillGpuVariantIndexForSettings(settings);
    const bool vertex =
        fillVariant == int(MeshGpuResourceCache::FillVariant::PerVertexQuality)
        || settings.pointColorSource == PointColorSource::PerVertexQuality;
    const bool face = fillVariant == int(MeshGpuResourceCache::FillVariant::PerFaceQuality);
    const bool edge = settings.edgeColorSource == EdgeColorSource::PerEdgeQuality;
    const bool vertexOnEdges = settings.edgeColorSource == EdgeColorSource::PerVertexQuality;
    const auto v = vertex || vertexOnEdges ? mapping(qualityRange(meshIndex, QualityElement::Vertex))
                                           : mapping({});
    const auto f = face ? mapping(qualityRange(meshIndex, QualityElement::Face)) : mapping({});
    const auto e = edge ? mapping(qualityRange(meshIndex, QualityElement::Edge)) : mapping({});
    return { QVector4D(v.first, v.second, f.first, f.second), QVector4D(e.first, e.second, 0.0f, 0.0f) };
}

void RenderWidget::bakeCurrentQualityMappingToVertexColor()
{
    if (!m_doc)
        return;

    const int meshIndex = m_doc->currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= m_doc->meshCount()) {
        m_doc->writeLog(
            tr("Cannot bake scalar colors: there is no current layer."),
            Document::LogSource::Application, Document::LogLevel::Error);
        return;
    }

    const auto &entry = m_doc->mesh(meshIndex);
    const bool hasVertexQuality =
        (entry.ioMask & vcg::tri::io::Mask::IOM_VERTQUALITY) != 0;
    if (!hasVertexQuality) {
        m_doc->writeLog(
            tr("Cannot bake scalar colors: the current layer has no per-vertex scalar."),
            Document::LogSource::Application, Document::LogLevel::Error);
        return;
    }
    if (histogramQualityElement(entry, m_renderSettings.qualityHistogramSource) != QualityElement::Vertex) {
        m_doc->writeLog(
            tr("Cannot bake to vertex color while the histogram shows another scalar. Switch the source to Auto or Per-Vertex."),
            Document::LogSource::Application, Document::LogLevel::Error);
        return;
    }

    // The checks above leave the per-vertex scalar as the one shown.
    const RenderQualityRange range = qualityRange(meshIndex, QualityElement::Vertex);
    if (!range.valid) {
        m_doc->writeLog(
            tr("Cannot bake scalar colors: the current scalar range is not finite."),
            Document::LogSource::Application, Document::LogLevel::Error);
        return;
    }

    const ColorMapRegistry &registry = ColorMapRegistry::instance();
    QString mapId = m_renderSettings.qualityHistogramColorMapId.trimmed().toLower();
    if (mapId != QStringLiteral("constant") && (mapId.isEmpty() || !registry.hasMap(mapId)))
        mapId = registry.fallbackMapId();

    MeshFilterParameterValues params;
    params.insert(QStringLiteral("minVal"), double(range.minV));
    params.insert(QStringLiteral("maxVal"), double(range.maxV));
    params.insert(QStringLiteral("perc"), 0.0);
    params.insert(QStringLiteral("zeroSym"), false);
    params.insert(QStringLiteral("colorMap"), qualityBakeFilterEnumColorMap(mapId));
    params.insert(QStringLiteral("invert"), m_renderSettings.qualityHistogramInvertColorMap);
    params.insert(QStringLiteral("colorMapId"), mapId);

    const QString filterKey =
        QStringLiteral("meshlab2.filter.colorproc::colorize_vertices_by_scalar");
    const QString label = tr("Bake Scalar to Vertex Color");
    m_doc->beginFilterProgress(label);
    // Document::runFilter logs the run's duration for every entry point; no timing here.
    const MeshFilterRunResult result = m_doc->runFilter(filterKey, params);

    if (!result.success) {
        const QString errorText = result.errorMessage.trimmed().isEmpty()
            ? tr("Unknown filter error")
            : result.errorMessage.trimmed();
        const QString msg = tr("Filter failed: %1").arg(errorText);
        m_doc->finishFilterProgress(false, msg);
        m_doc->writeLog(msg, Document::LogSource::Application, Document::LogLevel::Error);
        return;
    }

    if (MeshRenderMode *mode = mutableRenderModeForMesh(meshIndex)) {
        mode->fillMaterial = FillMaterial::Plain;
        mode->fillPlain.colorSource = FillColorSource::PerVertex;
        mode->pointColorSource = PointColorSource::PerVertex;
        if (entry.mesh.FN() > 0)
            mode->showFill = true;
        else
            mode->showPoints = true;
        if (meshIndex == m_doc->currentMeshIndex()) {
            refreshColorSourceAvailability();
            syncOverlaySettingsToCurrentMesh();
        }
    }

    QString status = tr("Baked the scalar color mapping into vertex colors");
    if (!result.infoMessages.isEmpty())
        status = result.infoMessages.back();
    m_doc->finishFilterProgress(true, status);
    update();
}

void RenderWidget::setActiveTool(InteractiveTool *tool)
{
    if (m_activeTool == tool)
        return;
    invalidateToolPick();
    if (m_activeTool) {
        if (m_doc)
            m_doc->writeLog(tr("Tool disengaged: %1").arg(m_activeTool->name()),
                            Document::LogSource::Application);
        m_activeTool->deactivate(true);
    }
    m_activeTool = tool;
    m_toolSuspended = false;
    m_toolOwnerIsCurrent = true;
    if (m_activeTool) {
        m_activeTool->activate(*this);
        if (m_doc)
            m_doc->writeLog(tr("Tool engaged: %1").arg(m_activeTool->name()),
                            Document::LogSource::Application);
    }
    applyToolCursor();
    updateToolStrip();
    update();
}

void RenderWidget::setToolOwnerIsCurrent(bool current)
{
    if (m_toolOwnerIsCurrent == current)
        return;
    m_toolOwnerIsCurrent = current;
    // Losing focus discards any half-finished gesture (it was bound to this view).
    if (!current && m_activeTool) {
        invalidateToolPick();
        m_activeTool->cancelGesture();
    }
    applyToolCursor();
    updateToolStrip();
    update();
}

bool RenderWidget::toolAllowedInCurrentMode() const
{
    // Tools project world positions to the screen through the view's own size and camera,
    // so in the grid arrangement every one of them would compute against the wrong
    // rectangle. Rather than let a selection land somewhere unrelated to the cursor, the
    // tool stays owned here and suspended -- the mouse drives the camera -- until the view
    // goes back to overlaying its layers.
    if (isLayerGridActive())
        return false;
    return m_viewMode == ViewMode::Scene3D
        || (m_viewMode == ViewMode::ParametrizationUV
            && m_activeTool && m_activeTool->supportsUvView())
        || (m_viewMode == ViewMode::RasterImage
            && m_activeTool && m_activeTool->supportsRasterView());
}

bool RenderWidget::isLayerGridActive() const
{
    // Not simply the setting: one visible layer, or a view showing UVs or a raster, draws
    // as a single tile and behaves exactly like the overlay arrangement.
    const std::vector<ViewTile> tiles = viewTiles(size());
    return tiles.size() > 1;
}

bool RenderWidget::toolLive() const
{
    return m_activeTool && m_toolOwnerIsCurrent && !m_toolSuspended
        && toolAllowedInCurrentMode();
}

void RenderWidget::applyToolCursor()
{
    if (!m_activeTool)
        unsetCursor();
    else if (toolLive())
        setCursor(m_activeTool->cursor());
    else // Tab-suspended or another view is current → camera cursor.
        setCursor(QCursor(QPixmap(QStringLiteral(":/img/cur_trackball.png")), 1, 1));
}

void RenderWidget::updateToolStrip()
{
    if (!m_toolStrip)
        return;
    if (!m_activeTool) {
        m_toolStrip->hide();
        return;
    }
    const ToolStrip::State state = !toolAllowedInCurrentMode() ? ToolStrip::State::Unavailable
        : !m_toolOwnerIsCurrent                               ? ToolStrip::State::NotCurrent
        : m_toolSuspended                                     ? ToolStrip::State::Camera
                                                              : ToolStrip::State::Live;
    m_toolStrip->sync(*m_activeTool, state);
    m_toolStrip->show();
    layoutOverlayButtons();
}

void RenderWidget::toggleToolSuspended()
{
    if (!m_activeTool)
        return;
    m_toolSuspended = !m_toolSuspended;
    applyToolCursor();
    updateToolStrip();
    update();
}

void RenderWidget::triggerToolControl(const QString &id, Qt::KeyboardModifiers modifiers)
{
    if (!m_activeTool || !toolAllowedInCurrentMode() || !m_activeTool->isControlEnabled(id))
        return;
    m_activeTool->triggerControl(id, modifiers);
    // An option may change the cursor (faces or vertices, the shape) as well as the strip.
    applyToolCursor();
    updateToolStrip();
    update();
}

QString RenderWidget::toolControlForKey(const QKeyEvent &e) const
{
    // Ctrl, Alt and Cmd belong to the menus: Cmd+A must still reach Select All there. Shift is
    // the tool's -- it adds to a selection, or turns an axis into the plane across it.
    if (!m_activeTool || (e.modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
        return {};
    for (const ToolControl &control : m_activeTool->controls()) {
        if (control.keys.contains(e.key()) && m_activeTool->isControlEnabled(control.id))
            return control.id;
    }
    return {};
}

bool RenderWidget::projectToWidget(const QVector3D &world, QPointF &widgetPos) const
{
    const QVector4D clip = projectionMatrix() * viewMatrix() * QVector4D(world, 1.0f);
    if (clip.w() <= 1e-6f)
        return false;
    const QRect scene = sceneRect();
    const QVector3D ndc = clip.toVector3DAffine();
    widgetPos = QPointF(scene.left() + (ndc.x() * 0.5f + 0.5f) * scene.width(),
                        scene.top() + (0.5f - ndc.y() * 0.5f) * scene.height());
    return std::isfinite(widgetPos.x()) && std::isfinite(widgetPos.y());
}

void RenderWidget::requestSurfacePick(QPoint pixel)
{
    scheduleDepthPick(pixel, PickPurpose::Tool);
}

void RenderWidget::scheduleDepthPick(QPoint pixel, PickPurpose purpose)
{
    if (!m_doc || m_doc->meshCount() <= 0)
        return;
    // The raster view picks for a tool only, through the raster's camera: there is nothing to
    // recentre on, and no current layer to choose by a click on the photo.
    const int ri = m_doc->currentRasterIndex();
    const bool rasterPick = m_viewMode == ViewMode::RasterImage && purpose == PickPurpose::Tool
        && ri >= 0 && m_doc->raster(ri).shot.isValid();
    if (m_viewMode != ViewMode::Scene3D && !rasterPick)
        return;
    m_depthPickPos = pixel;
    ++m_depthPickSequence; // reject stale in-flight picks
    m_depthPickPending = true;
    m_depthPickPurpose = purpose;
    update();
}

void RenderWidget::invalidateToolPick()
{
    ++m_depthPickSequence;
    m_depthPickPending = false;
}

void RenderWidget::keyPressEvent(QKeyEvent *e)
{
    if (e && toolAllowedInCurrentMode() && m_activeTool) {
        // A tool running a modal gesture owns Esc and Tab: Esc must cancel the
        // gesture, not tear the whole tool down, and Tab must not hand the mouse
        // to the camera mid-drag. A second Esc, with no gesture left in flight,
        // falls through to the exit below.
        if (m_activeTool->gestureInFlight()
            && (e->key() == Qt::Key_Escape || e->key() == Qt::Key_Tab)) {
            if (m_activeTool->keyPress(e)) {
                updateToolStrip();
                update();
                e->accept();
                return;
            }
        }
        // Esc cancels a gesture the tool did not take the key for, and otherwise exits
        // the tool; MainWindow syncs the toolbar/menu state.
        if (e->key() == Qt::Key_Escape) {
            cancelGestureOrExitTool();
            e->accept();
            return;
        }
        // Tab flips the mouse between the tool and the camera without leaving
        // the tool (MeshLab's "suspend editing").
        if (e->key() == Qt::Key_Tab) {
            toggleToolSuspended();
            e->accept();
            return;
        }
        // Other keys go to the tool only while it owns the mouse: first to the control that
        // lists the key -- the same one its button in the strip runs -- then to the tool's own
        // gesture keys.
        if (toolLive()) {
            const QString control = toolControlForKey(*e);
            if (!control.isEmpty()) {
                // Holding a key down does not repeat it: inverting twice undoes itself, and one
                // ring per auto-repeat tick would flood the undo history on a large mesh.
                if (!e->isAutoRepeat()) {
                    triggerToolControl(control, e->modifiers());
                    m_toolStrip->flash(control);
                }
                e->accept();
                return;
            }
            if (m_activeTool->keyPress(e)) {
                applyToolCursor();
                updateToolStrip();
                e->accept();
                update();
                return;
            }
        }
        // A modifier (Shift/Ctrl/…) may have changed the tool's cursor.
        applyToolCursor();
    }
    QRhiWidget::keyPressEvent(e);
}

void RenderWidget::keyReleaseEvent(QKeyEvent *e)
{
    // Releasing a modifier reverts the tool cursor (e.g. + back to plain rect).
    if (toolAllowedInCurrentMode() && m_activeTool)
        applyToolCursor();
    QRhiWidget::keyReleaseEvent(e);
}

void RenderWidget::mousePressEvent(QMouseEvent *e)
{
    // A press in a view that is not current only makes it current: it does not also pick a
    // layer, here or in the grid, since that is what a click to focus a view would do by chance.
    const bool wasCurrent = m_isCurrentView;
    m_layerClickCandidate = false;
    m_layerClickTimer->stop();   // a second press: the click before it picks nothing
    emit viewActivated(this);
    setFocus(Qt::MouseFocusReason); // ensure the view receives key events for tools
    if (toolAllowedInCurrentMode() && toolLive() && m_activeTool->mousePress(e)) {
        if (e)
            e->accept();
        update();
        return;
    }
    if (m_viewMode == ViewMode::ParametrizationUV) {
        if (e && (e->button() == Qt::LeftButton || e->button() == Qt::MiddleButton)) {
            m_uvPanning = true;
            m_uvLastMousePos = e->position().toPoint();
            e->accept();
            return;
        }
        QRhiWidget::mousePressEvent(e);
        return;
    }
    if (m_viewMode == ViewMode::RasterImage) {
        if (e && (e->button() == Qt::LeftButton || e->button() == Qt::MiddleButton)) {
            m_rasterPanning = true;
            m_rasterLastMousePos = e->position().toPoint();
            e->accept();
            return;
        }
        if (e)
            e->accept();
        return;
    }
    // A press that stops the camera moving was meant to stop it, not to pick a layer.
    const bool cameraWasMoving = m_centerAnimActive || m_cameraAnimActive;
    cancelCenterAnimation();
    cancelCameraAnimation();
    // Alt+Left → tip the clipping plane. Alt rather than Ctrl because macOS turns a
    // Ctrl+click into a right-click before Qt ever sees it, so Ctrl+drag is not a chord
    // this application can rely on; Ctrl+Shift+wheel, which macOS leaves alone, keeps the
    // plane's other gesture.
    if (e
        && e->button() == Qt::LeftButton
        && (e->modifiers() & Qt::AltModifier)
        && !(e->modifiers() & Qt::ControlModifier)
        && !(e->modifiers() & Qt::ShiftModifier)) {
        m_clipPlaneDragActive = true;
        m_clipPlaneDragLastPos = e->position();
        showInteractionStatusOverlay(tr("Tipping the clipping plane — Alt+drag"));
        e->accept();
        return;
    }
    // Ctrl+Shift+Left → rotate the headlight, or turn the environment where that is what
    // lights the current layer; Alt swaps the two.
    if (e
        && e->button() == Qt::LeftButton
        && (e->modifiers() & Qt::ShiftModifier)
        && (e->modifiers() & Qt::ControlModifier)) {
        m_lightDragActive = true;
        m_environmentDragActive = lightDragTurnsEnvironment(e->modifiers());
        m_lightDragLastPos = e->position();
        showLightGizmo();
        showInteractionStatusOverlay(m_environmentDragActive
                                         ? tr("Turning the environment — Ctrl+Shift+drag")
                                         : tr("Rotating light — Ctrl+Shift+drag"));
        e->accept();
        return;
    }
    // Clicking a tile makes its layer current. Without it the grid is only a way of looking
    // at several layers; with it, it is also the way you pick one -- and the marked tile and
    // highlighted caption say immediately which one you got.
    if (m_doc && wasCurrent) {
        const int clickedLayer = layerAtViewPoint(e->position().toPoint());
        if (clickedLayer >= 0 && clickedLayer != m_doc->currentMeshIndex())
            m_doc->setCurrentMeshIndex(clickedLayer);
    }
    // In the overlaid arrangement the layer under the cursor is found by a pick, on release,
    // and only for a plain click: a press that becomes a drag is a rotation, and Shift, Ctrl
    // and Alt start the roll, the pan, the light and the clipping plane.
    m_layerClickCandidate = wasCurrent && !cameraWasMoving && e->button() == Qt::LeftButton
        && e->modifiers() == Qt::NoModifier && !isLayerGridActive();
    m_layerClickPressPos = e->position().toPoint();

    // Every tile shares one camera, but the arcball is sized to the viewport the drag
    // happens in: a drag inside a quarter-sized tile measured against the whole view would
    // turn the camera at a quarter of the speed the cursor suggests. Latching the tile at
    // press means leaving it mid-drag changes nothing.
    m_navigationTileRect = navigationTileRectAt(e->position());
    const QPointF local = e->position() - QPointF(m_navigationTileRect.topLeft());
    const QMouseEvent tileEvent(
        e->type(), local, local, e->button(), e->buttons(), e->modifiers());
    m_trackball.mousePress(&tileEvent, m_navigationTileRect.size());
}

void RenderWidget::mouseDoubleClickEvent(QMouseEvent *e)
{
    // The first click of the pair was not a click on its own: it picks no layer.
    m_layerClickTimer->stop();
    m_layerClickCandidate = false;
    emit viewActivated(this);
    if (e && toolAllowedInCurrentMode() && toolLive() && m_activeTool->mouseDoubleClick(e)) {
        e->accept();
        update();
        return;
    }
    if (m_viewMode == ViewMode::ParametrizationUV) {
        if (e && e->button() == Qt::LeftButton) {
            const QSize sz(qMax(1, width()), qMax(1, height()));
            const QPointF p = e->position();
            const auto screenToUv = [&](const QPointF &screenPos, float zoom, const QVector2D &pan) {
                const float aspect = float(sz.width()) / float(sz.height());
                const float xLim = (aspect >= 1.0f) ? aspect : 1.0f;
                const float yLim = (aspect >= 1.0f) ? 1.0f : (1.0f / qMax(1e-6f, aspect));
                const float ndcX = 2.0f * (float(screenPos.x()) / float(sz.width())) - 1.0f;
                const float ndcY = 1.0f - 2.0f * (float(screenPos.y()) / float(sz.height()));
                return QVector2D(
                    pan.x() + ndcX * xLim / qMax(1e-6f, zoom),
                    pan.y() + ndcY * yLim / qMax(1e-6f, zoom));
            };

            const QVector2D clickedUv = screenToUv(p, qMax(1e-6f, m_uvZoom), m_uvPan);
            m_uvPan = clickedUv;
            m_uvZoom = std::clamp(m_uvZoom * 1.35f, 0.05f, 5000.0f);
            m_uvFitRequested = false;
            update();
            e->accept();
            return;
        }
        QRhiWidget::mouseDoubleClickEvent(e);
        return;
    }
    if (m_viewMode == ViewMode::RasterImage) {
        if (e && e->button() == Qt::LeftButton) {
            const QSize sz(qMax(1, width()), qMax(1, height()));
            const QVector2D clickedRaster = rasterScreenToImage(e->position(), sz);
            m_rasterPan = clickedRaster;
            m_rasterZoom = std::clamp(
                m_rasterZoom * 1.35f,
                RenderWidgetInternal::kImageViewMinZoom,
                RenderWidgetInternal::kImageViewMaxZoom);
            update();
            e->accept();
            return;
        }
        if (e)
            e->accept();
        return;
    }
    if (!e || m_doc->meshCount() <= 0)
        return;
    if (e->button() != Qt::LeftButton)
        return;
    // Debug level: if a double-click ever seems to do nothing, the log says whether the event
    // reached the view and whether a pick was still outstanding when it did.
    m_doc->writeLog(
        tr("Double-click at (%1, %2): pick requested%3.")
            .arg(e->position().toPoint().x()).arg(e->position().toPoint().y())
            .arg(m_depthPickInFlight ? tr(", the previous one still in flight") : QString()),
        Document::LogSource::Application,
        Document::LogLevel::Debug);
    m_depthPickPos = e->position().toPoint();
    ++m_depthPickSequence;  /* bump sequence so stale async callbacks are rejected */
    m_depthPickPending = true;
    m_depthPickPurpose = PickPurpose::Recenter;
    update();
    e->accept();
}

void RenderWidget::mouseReleaseEvent(QMouseEvent *e)
{
    emit viewActivated(this);
    if (toolAllowedInCurrentMode() && toolLive() && m_activeTool->mouseRelease(e)) {
        if (e)
            e->accept();
        update();
        return;
    }
    if (m_viewMode == ViewMode::ParametrizationUV) {
        m_uvPanning = false;
        if (e)
            e->accept();
        return;
    }
    if (m_viewMode == ViewMode::RasterImage) {
        m_rasterPanning = false;
        if (e)
            e->accept();
        return;
    }
    m_trackball.mouseRelease(e);
    if (m_layerClickCandidate && e && e->button() == Qt::LeftButton) {
        m_layerClickCandidate = false;
        m_layerClickPos = e->position().toPoint();
        m_layerClickTimer->start(QApplication::doubleClickInterval());
    }
    if (m_lightDragActive && e && e->buttons() == Qt::NoButton) {
        m_lightDragActive = false;
        m_environmentDragActive = false;
        m_lightGizmo->fadeOut();
        update();
    }
    if (m_clipPlaneDragActive && e && e->buttons() == Qt::NoButton) {
        m_clipPlaneDragActive = false;
        update();
    }
}

void RenderWidget::mouseMoveEvent(QMouseEvent *e)
{
    if (e && e->buttons() != Qt::NoButton)
        emit viewActivated(this);
    if (m_layerClickCandidate && e
        && (e->position().toPoint() - m_layerClickPressPos).manhattanLength()
               >= QApplication::startDragDistance())
        m_layerClickCandidate = false;
    if (toolAllowedInCurrentMode() && toolLive() && m_activeTool->mouseMove(e)) {
        if (e)
            e->accept();
        applyToolCursor(); // a tool's cursor may follow what is under the pointer
        update();
        return;
    }
    if (m_viewMode == ViewMode::ParametrizationUV) {
        if (!e || !m_uvPanning)
            return;
        const QPointF pos = e->position();
        const QSize sz(qMax(1, width()), qMax(1, height()));
        const auto screenToUv = [&](const QPointF &screenPos, float zoom, const QVector2D &pan) {
            const float aspect = float(sz.width()) / float(sz.height());
            const float xLim = (aspect >= 1.0f) ? aspect : 1.0f;
            const float yLim = (aspect >= 1.0f) ? 1.0f : (1.0f / qMax(1e-6f, aspect));
            const float ndcX = 2.0f * (float(screenPos.x()) / float(sz.width())) - 1.0f;
            const float ndcY = 1.0f - 2.0f * (float(screenPos.y()) / float(sz.height()));
            return QVector2D(
                pan.x() + ndcX * xLim / qMax(1e-6f, zoom),
                pan.y() + ndcY * yLim / qMax(1e-6f, zoom));
        };
        const QVector2D uvBefore = screenToUv(QPointF(m_uvLastMousePos), m_uvZoom, m_uvPan);
        const QVector2D uvAfter = screenToUv(pos, m_uvZoom, m_uvPan);
        m_uvPan += (uvBefore - uvAfter);
        m_uvLastMousePos = pos.toPoint();
        update();
        e->accept();
        return;
    }
    if (m_viewMode == ViewMode::RasterImage) {
        if (!e || !m_rasterPanning)
            return;
        const QPointF pos = e->position();
        const QSize sz(qMax(1, width()), qMax(1, height()));
        const QVector2D rasterBefore = rasterScreenToImage(QPointF(m_rasterLastMousePos), sz);
        const QVector2D rasterAfter = rasterScreenToImage(pos, sz);
        m_rasterPan += (rasterBefore - rasterAfter);
        m_rasterLastMousePos = pos.toPoint();
        update();
        if (e)
            e->accept();
        return;
    }
    if (m_clipPlaneDragActive) {
        if (e && (e->buttons() & Qt::LeftButton)) {
            const QPointF pos = e->position();
            const QPointF delta = pos - m_clipPlaneDragLastPos;
            m_clipPlaneDragLastPos = pos;
            if (tipClipPlane(delta))
                showInteractionStatusOverlay(clipPlaneStatusText());
        }
        if (e)
            e->accept();
        return;
    }
    if (m_lightDragActive) {
        if (e && (e->buttons() & Qt::LeftButton)) {
            const QPointF pos = e->position();
            const QPointF delta = pos - m_lightDragLastPos;
            m_lightDragLastPos = pos;
            const QQuaternion turn = lightDragRotation(delta);
            if (!turn.isIdentity() && m_environmentDragActive) {
                // The turn is in view space and the orientation in the scene's: conjugated by
                // the view's rotation, so the environment turns on screen as the light does.
                const QQuaternion view = viewRotation(m_trackball.viewMatrix());
                RenderSettings next = m_renderSettings;
                next.environmentOrientation =
                    (view.inverted() * turn * view * next.environmentOrientation).normalized();
                setRenderSettings(next);
                showLightGizmo();
            } else if (!turn.isIdentity()) {
                m_lightRotation = (turn * m_lightRotation).normalized();
                showLightGizmo();
                update();
            }
        }
        e->accept();
        return;
    }
    if (m_navigationTileRect.isEmpty())
        m_navigationTileRect = navigationTileRectAt(e->position());
    const QPointF local = e->position() - QPointF(m_navigationTileRect.topLeft());
    const QMouseEvent tileEvent(
        e->type(), local, local, e->button(), e->buttons(), e->modifiers());
    if (m_trackball.mouseMove(&tileEvent, m_navigationTileRect.size()))
        update();
}

void RenderWidget::wheelEvent(QWheelEvent *e)
{
    emit viewActivated(this);
    if (m_viewMode == ViewMode::ParametrizationUV) {
        if (!e) {
            return;
        }
        const QPoint numDegrees = e->angleDelta();
        const float steps = float(numDegrees.y()) / 120.0f;
        if (std::abs(steps) < 1e-4f) {
            e->accept();
            return;
        }

        const QSize sz(qMax(1, width()), qMax(1, height()));
        if (sz.width() <= 0 || sz.height() <= 0) {
            e->accept();
            return;
        }

        const QPointF p = e->position();
        const float oldZoom = qMax(1e-6f, m_uvZoom);
        const float zoomFactor = std::pow(1.15f, steps);
        const float newZoom = std::clamp(oldZoom * zoomFactor, 0.05f, 5000.0f);

        const auto screenToUv = [&](const QPointF &screenPos, float zoom, const QVector2D &pan) {
            const float aspect = float(sz.width()) / float(sz.height());
            const float xLim = (aspect >= 1.0f) ? aspect : 1.0f;
            const float yLim = (aspect >= 1.0f) ? 1.0f : (1.0f / qMax(1e-6f, aspect));
            const float ndcX = 2.0f * (float(screenPos.x()) / float(sz.width())) - 1.0f;
            const float ndcY = 1.0f - 2.0f * (float(screenPos.y()) / float(sz.height()));
            return QVector2D(
                pan.x() + ndcX * xLim / qMax(1e-6f, zoom),
                pan.y() + ndcY * yLim / qMax(1e-6f, zoom));
        };

        const QVector2D uvBefore = screenToUv(p, oldZoom, m_uvPan);
        m_uvZoom = newZoom;
        const QVector2D uvAfter = screenToUv(p, m_uvZoom, m_uvPan);
        m_uvPan += (uvBefore - uvAfter);
        update();
        e->accept();
        return;
    }
    if (m_viewMode == ViewMode::RasterImage) {
        if (e) {
            const QPoint numDegrees = e->angleDelta();
            const float steps = float(numDegrees.y()) / 120.0f;
            if (std::abs(steps) >= 1e-4f) {
                if (e->modifiers() & Qt::ControlModifier) {
                    stepCurrentLayerOpacity(CurrentLayerKind::Raster, steps);
                } else {
                    const QSize sz(qMax(1, width()), qMax(1, height()));
                    const QPointF p = e->position();
                    const QVector2D rasterBefore = rasterScreenToImage(p, sz);
                    const float oldZoom = qMax(1e-6f, m_rasterZoom);
                    const float zoomFactor = std::pow(1.15f, steps);
                    m_rasterZoom = std::clamp(
                        oldZoom * zoomFactor,
                        RenderWidgetInternal::kImageViewMinZoom,
                        RenderWidgetInternal::kImageViewMaxZoom);
                    const QVector2D rasterAfter = rasterScreenToImage(p, sz);
                    m_rasterPan += (rasterBefore - rasterAfter);
                    update();
                }
            }
            e->accept();
        }
        return;
    }
    cancelCenterAnimation();
    const Qt::KeyboardModifiers mods = e ? e->modifiers() : Qt::NoModifier;
    const bool ctrl = (mods & Qt::ControlModifier);
    const bool fovMode = (mods & Qt::ShiftModifier) && !ctrl;
    // Ctrl+wheel sets the current layer's opacity, as it does a raster's in the raster view.
    // Ctrl+Shift+wheel slides the clipping plane. It used to scale nearClipRatio, which cut
    // into the object as a side effect of ruining the depth buffer on the way back out -- at
    // the bottom of its range the depth resolution at the object is two percent of its radius,
    // which is what made a wireframe shimmer while scrubbing. The plane does the same job
    // without touching the frustum.
    if (ctrl) {
        const float steps = e ? float(e->angleDelta().y()) / 120.0f : 0.0f;
        if (std::abs(steps) >= 1e-4f) {
            if (mods & Qt::ShiftModifier) {
                if (slideClipPlane(steps))
                    showInteractionStatusOverlay(clipPlaneStatusText());
            } else {
                stepCurrentLayerOpacity(CurrentLayerKind::Mesh, steps);
            }
        }
        if (e)
            e->accept();
        return;
    }
    const bool changed = m_trackball.wheel(e);
    // Orthographic has no field of view to read out, and a notch that goes nowhere further in
    // it is still worth confirming -- otherwise the wheel looks dead.
    if (fovMode && (changed || m_trackball.isOrthographic())) {
        showInteractionStatusOverlay(
            m_trackball.isOrthographic()
                ? tr("FOV: orthographic")
                : tr("FOV: %1 deg").arg(m_trackball.fovYDegrees(), 0, 'f', 1));
    }
    if (changed)
        update();
}

void RenderWidget::stepCurrentLayerOpacity(CurrentLayerKind kind, float steps)
{
    if (!m_doc)
        return;
    const bool mesh = kind == CurrentLayerKind::Mesh;
    const int index = mesh ? m_doc->currentMeshIndex() : m_doc->currentRasterIndex();
    const int count = mesh ? m_doc->meshCount() : m_doc->rasterCount();
    if (index < 0 || index >= count)
        return;
    // Five percent a notch, on the hundredths a slider shows, so the wheel lands on round values.
    const float opacity = std::round((layerOpacity(kind, index) + steps * 0.05f) * 100.0f) / 100.0f;
    setLayerOpacity(kind, index, opacity);
    const QString name = mesh ? m_doc->mesh(index).name : m_doc->raster(index).name;
    showInteractionStatusOverlay(
        tr("%1 opacity: %2%").arg(name).arg(std::lround(layerOpacity(kind, index) * 100.0f)));
}

void RenderWidget::showStatePreview(const QPixmap &snapshot, const QString &label)
{
    if (!m_statePreview)
        m_statePreview = new StatePreviewOverlay(this);
    auto *overlay = static_cast<StatePreviewOverlay *>(m_statePreview);
    overlay->setGeometry(rect());
    overlay->setPreview(snapshot, label);
    overlay->show();
    overlay->raise();
}

void RenderWidget::hideStatePreview()
{
    if (m_statePreview)
        m_statePreview->hide();
}

void RenderWidget::resizeEvent(QResizeEvent *e)
{
    QRhiWidget::resizeEvent(e);
    if (m_currentViewIndicator)
        m_currentViewIndicator->setGeometry(rect().adjusted(1, 1, -1, -1));
    if (m_toolOverlayWidget)
        m_toolOverlayWidget->setGeometry(rect());
    if (m_statePreview)
        m_statePreview->setGeometry(rect());
    updateQualityHistogramOverlay();
    layoutOverlayButtons();
}

// What Esc and the strip's Exit button do: cancel what is under way, and only then leave
// the tool.
void RenderWidget::cancelGestureOrExitTool()
{
    if (m_activeTool && m_activeTool->gestureInFlight()) {
        invalidateToolPick();
        m_activeTool->cancelGesture();
        updateToolStrip();
        update();
    } else {
        emit toolExitRequested();
    }
}
