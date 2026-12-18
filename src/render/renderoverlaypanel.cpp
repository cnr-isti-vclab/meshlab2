#include "renderoverlaypanel.h"
#include "preferences.h"
#include "colormap.h"
#include "environmentmap.h"
#include "assetfolders.h"
#include "filedialogdirectory.h"
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QEvent>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace {

// The per-layer passes, whose fields RenderWidget knows how to copy to every layer. The
// view-wide ones (View Settings, Scalar Histogram, Clipping Plane) have nothing per-layer
// to copy, so offering the gesture there would look like it had done something.
bool passSupportsApplyToAll(RenderPass pass)
{
    switch (pass) {
    case RenderPass::BoundingBox:
    case RenderPass::Points:
    case RenderPass::Edges:
    case RenderPass::Wireframe:
    case RenderPass::Fill:
    case RenderPass::Selection:
    case RenderPass::DecoratorNormals:
    case RenderPass::DecoratorBoundary:
        return true;
    default:
        return false;
    }
}

// One name per button, shared by its tooltip, its arrow's tooltip and the title of its
// panel, so the three cannot disagree again. None of them says "pass": that is the
// renderer's word, not the user's. View Settings is the one button that is not a pass at
// all -- it holds the view's own settings -- and its name says so.
QString passName(RenderPass pass)
{
    switch (pass) {
    case RenderPass::CurrentMesh: return QObject::tr("View Settings");
    case RenderPass::BoundingBox: return QObject::tr("Bounding Box");
    case RenderPass::Points: return QObject::tr("Points");
    case RenderPass::Edges: return QObject::tr("Edges");
    case RenderPass::Wireframe: return QObject::tr("Wireframe");
    case RenderPass::Fill: return QObject::tr("Fill");
    case RenderPass::Selection: return QObject::tr("Selection");
    case RenderPass::DecoratorNormals: return QObject::tr("Normals");
    case RenderPass::DecoratorBoundary: return QObject::tr("Boundaries");
    case RenderPass::QualityHistogram: return QObject::tr("Scalar Histogram");
    case RenderPass::ClipPlane: return QObject::tr("Clipping Plane");
    }
    return QString();
}

// What the button shows and where -- on the current layer or across the whole view, which
// the icon cannot say -- with any shortcut on a line of its own.
QString passButtonToolTip(RenderPass pass)
{
    QString what;
    switch (pass) {
    case RenderPass::CurrentMesh:
        what = QObject::tr("outline, gizmos, cameras and background of the whole view");
        break;
    case RenderPass::Selection:
        what = QObject::tr("show the selected elements of the current layer");
        break;
    case RenderPass::DecoratorNormals:
        what = QObject::tr("show normals and curvature directions of the current layer");
        break;
    case RenderPass::DecoratorBoundary:
        what = QObject::tr("show boundaries, seams and non-manifold elements of the current layer");
        break;
    case RenderPass::QualityHistogram:
        what = QObject::tr("show the scalar distribution of the current layer beside the view");
        break;
    case RenderPass::ClipPlane:
        what = QObject::tr("cut the whole view\nCtrl+Shift+wheel to slide it, Alt+drag to tip it");
        break;
    default:
        what = QObject::tr("show on the current layer");
        break;
    }
    QString tip = QObject::tr("%1: %2").arg(passName(pass), what);
    if (passSupportsApplyToAll(pass))
        tip += QLatin1Char('\n') + QObject::tr("Shift-click: apply to all layers");
    return tip;
}

// View Settings is already a name for settings, so its arrow does not say it twice.
QString passArrowToolTip(RenderPass pass)
{
    if (pass == RenderPass::CurrentMesh)
        return passName(pass);
    return QObject::tr("%1 settings").arg(passName(pass));
}
const QColor kAccentColor(36, 132, 210);
// A light arrow with a dark outline reads on any background the view can have, light, dark
// or the mid gray where a darker arrow used to vanish.
const QColor kNeutralArrowColor(200, 200, 200);
const QColor kActiveArrowColor(36, 132, 210);
const QColor kArrowOutlineColor(30, 30, 30, 220);
constexpr int kPassButtonSize = 28;
constexpr int kPassIconSize = 24;
constexpr int kPassArrowWidth = 28;
constexpr int kPassArrowHeight = 14;
constexpr int kSettingsRowHeight = 20;
constexpr int kColorButtonSize = 16;
constexpr Qt::Alignment kSettingsLabelAlignment = Qt::AlignRight | Qt::AlignVCenter;
constexpr int kPbrSourceRole = Qt::UserRole + 100;
constexpr int kPbrTextureIndexRole = Qt::UserRole + 101;

// Several fields on one row of a form: an input's source, then what goes with it. The first
// takes the room left over.
QWidget *makeFieldRow(std::initializer_list<QWidget *> fields, QWidget *parentWidget)
{
    auto *container = new QWidget(parentWidget);
    auto *layout = new QHBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    bool first = true;
    for (QWidget *field : fields) {
        layout->addWidget(field, first ? 1 : 0);
        first = false;
    }
    return container;
}

QWidget *makeCenteredFieldContainer(QWidget *fieldWidget, QWidget *parentWidget)
{
    auto *container = new QWidget(parentWidget);
    auto *layout = new QHBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    const QSize fieldHint = fieldWidget->sizeHint();
    if (auto *checkBox = qobject_cast<QCheckBox *>(fieldWidget)) {
        Q_UNUSED(checkBox);
        // Keep checkbox indicator fully visible even in narrow field columns.
        fieldWidget->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        fieldWidget->setMinimumWidth(fieldHint.width() + 2);
        fieldWidget->setMaximumWidth(fieldHint.width() + 2);
    }

    layout->addWidget(fieldWidget, 0, Qt::AlignLeft | Qt::AlignVCenter);
    layout->addStretch(1);
    container->setMinimumWidth(fieldHint.width() + 2);
    container->setMinimumHeight(kSettingsRowHeight);
    return container;
}

void applyUniformFormRowHeights(QFormLayout *form)
{
    if (!form)
        return;

    for (int row = 0; row < form->rowCount(); ++row) {
        if (QLayoutItem *labelItem = form->itemAt(row, QFormLayout::LabelRole)) {
            if (QWidget *labelWidget = labelItem->widget()) {
                if (auto *label = qobject_cast<QLabel *>(labelWidget))
                    label->setAlignment(kSettingsLabelAlignment);
                QSizePolicy labelPolicy = labelWidget->sizePolicy();
                labelPolicy.setVerticalPolicy(QSizePolicy::Fixed);
                labelWidget->setSizePolicy(labelPolicy);
                labelWidget->setMinimumHeight(kSettingsRowHeight);
            }
        }

        if (QLayoutItem *fieldItem = form->itemAt(row, QFormLayout::FieldRole)) {
            if (QWidget *fieldWidget = fieldItem->widget()) {
                if (fieldWidget->minimumHeight() != fieldWidget->maximumHeight())
                    fieldWidget->setMinimumHeight(kSettingsRowHeight);
            }
        }
    }
}

class PassArrowButton final : public QToolButton
{
public:
    explicit PassArrowButton(QWidget *parent = nullptr)
        : QToolButton(parent)
    {
        setCheckable(true);
        setAutoRaise(true);
        setCursor(Qt::PointingHandCursor);
        setFixedSize(kPassArrowWidth, kPassArrowHeight);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(kArrowOutlineColor, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        // Blue means "this panel is open" and nothing else. It used to light up under the
        // mouse as well, which made every arrow look open while being pointed at.
        p.setBrush(isChecked() ? kActiveArrowColor : kNeutralArrowColor);

        const qreal triW = 18.0;
        const qreal triH = 11.0;
        const qreal cx = width() / 2.0;
        const qreal top = (height() - triH) / 2.0;
        // Down opens the panel; once it is open the arrow points up, toward closing it.
        const bool open = isChecked();
        const qreal base = open ? top + triH : top;
        const qreal tip = open ? top : top + triH;
        QPolygonF poly;
        poly << QPointF(cx - triW / 2, base)
             << QPointF(cx + triW / 2, base)
             << QPointF(cx, tip);
        p.drawPolygon(poly);
    }
};

class CurrentPageStackedWidget final : public QStackedWidget
{
public:
    explicit CurrentPageStackedWidget(QWidget *parent = nullptr)
        : QStackedWidget(parent)
    {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        connect(this, &QStackedWidget::currentChanged, this, [this]() {
            updateGeometry();
        });
    }

    QSize sizeHint() const override
    {
        if (QWidget *page = currentWidget())
            return page->sizeHint();
        return QStackedWidget::sizeHint();
    }

    QSize minimumSizeHint() const override
    {
        if (QWidget *page = currentWidget())
            return page->minimumSizeHint();
        return QStackedWidget::minimumSizeHint();
    }

    // QStackedLayout answers height-for-width with at least the minimum height of its
    // tallest page, hidden or not. One word-wrapped label on a page was enough to stretch
    // that page to the height of View Settings; declining height-for-width leaves every
    // page to the two size hints above.
    bool hasHeightForWidth() const override { return false; }
};
}

RenderOverlayPanel::RenderOverlayPanel(QWidget *parent)
    : QWidget(parent)
{
    auto *panelLayout = new QVBoxLayout(this);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->setSpacing(1);

    auto *buttonRow = new QWidget(this);
    auto *buttonLayout = new QHBoxLayout(buttonRow);
    buttonLayout->setContentsMargins(0, 0, 0, 0);
    buttonLayout->setSpacing(3);
    panelLayout->addWidget(buttonRow);

    // No :hover rule. A button shows whether it is on and whether its panel is open, and
    // pointing at it changes neither; a hover background, coming after :checked, used to
    // paint over the on state of whatever button the mouse was on.
    const QString passButtonStyle = QStringLiteral(
        "QToolButton { background: rgba(250,250,250,165); border: 1px solid rgba(40,40,40,115); border-radius: 4px; }"
        "QToolButton:checked { background: rgba(%1,%2,%3,195); border-color: rgba(%1,%2,%3,220); }"
        "QToolButton[settingsTarget=\"true\"] { border: 2px solid rgba(%1,%2,%3,210); }")
            .arg(kAccentColor.red()).arg(kAccentColor.green()).arg(kAccentColor.blue());

    auto makeButton = [this, &passButtonStyle](const QString &iconPath, RenderPass pass) {
        auto *btn = new QToolButton(this);
        btn->setIcon(QIcon(iconPath));
        btn->setToolTip(passButtonToolTip(pass));
        // The buttons show only an icon, so this is the name a screen reader, and any
        // script driving the UI through the accessibility tree, finds them by.
        btn->setAccessibleName(passName(pass));
        btn->setCheckable(true);
        btn->setAutoRaise(false);
        btn->setIconSize(QSize(kPassIconSize, kPassIconSize));
        btn->setFixedSize(kPassButtonSize, kPassButtonSize);
        btn->setStyleSheet(passButtonStyle);
        return btn;
    };

    m_currentMeshButton = makeButton(QStringLiteral(":/img/global.png"), RenderPass::CurrentMesh);
    m_currentMeshButton->setCheckable(false);
    m_normalsDecoratorsButton =
        makeButton(QStringLiteral(":/img/normals.png"), RenderPass::DecoratorNormals);
    m_boundaryDecoratorsButton =
        makeButton(QStringLiteral(":/img/boundary.png"), RenderPass::DecoratorBoundary);
    m_bboxButton = makeButton(QStringLiteral(":/img/box.png"), RenderPass::BoundingBox);
    m_pointsButton = makeButton(QStringLiteral(":/img/points.png"), RenderPass::Points);
    m_edgesButton = makeButton(QStringLiteral(":/img/edge-mesh.png"), RenderPass::Edges);
    m_wireButton = makeButton(QStringLiteral(":/img/wire.png"), RenderPass::Wireframe);
    m_fillButton = makeButton(QStringLiteral(":/img/flat.png"), RenderPass::Fill);
    m_selectionButton = makeButton(QStringLiteral(":/img/selected.png"), RenderPass::Selection);
    m_qualityHistogramButton =
        makeButton(QStringLiteral(":/img/histogram.png"), RenderPass::QualityHistogram);
    m_clipPlaneButton = makeButton(QStringLiteral(":/img/clipplane.png"), RenderPass::ClipPlane);

    buttonLayout->addWidget(m_currentMeshButton);
    buttonLayout->addWidget(m_bboxButton);
    buttonLayout->addWidget(m_pointsButton);
    buttonLayout->addWidget(m_edgesButton);
    buttonLayout->addWidget(m_wireButton);
    buttonLayout->addWidget(m_fillButton);
    buttonLayout->addWidget(m_selectionButton);
    buttonLayout->addWidget(m_normalsDecoratorsButton);
    buttonLayout->addWidget(m_boundaryDecoratorsButton);
    buttonLayout->addWidget(m_qualityHistogramButton);
    buttonLayout->addWidget(m_clipPlaneButton);

    m_normalsDecoratorsButton->setChecked(false);
    m_boundaryDecoratorsButton->setChecked(false);
    m_bboxButton->setChecked(false);
    m_pointsButton->setChecked(false);
    m_edgesButton->setChecked(false);
    m_wireButton->setChecked(true);
    m_fillButton->setChecked(true);
    m_selectionButton->setChecked(false);
    m_qualityHistogramButton->setChecked(false);
    m_clipPlaneButton->setChecked(m_globalSettings.clipPlaneEnabled);

    auto *arrowRow = new QWidget(this);
    auto *arrowLayout = new QHBoxLayout(arrowRow);
    arrowLayout->setContentsMargins(0, 0, 0, 0);
    arrowLayout->setSpacing(3);
    panelLayout->addWidget(arrowRow);

    auto makeArrowButton = [arrowRow](RenderPass pass) {
        auto *btn = new PassArrowButton(arrowRow);
        btn->setToolTip(passArrowToolTip(pass));
        return btn;
    };
    auto makeColorButton = [this](QWidget *parentWidget) {
        auto *btn = new QPushButton(parentWidget);
        btn->setText(QString());
        btn->setToolTip(tr("Click to choose a new color"));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFixedSize(kColorButtonSize, kColorButtonSize);
        return btn;
    };
    // One small look for every button that acts rather than sets: Apply to all, and the
    // buttons that hand what the view shows to a filter (Bake to Vertex Color, Trim Current
    // Layer) or pin it (Freeze to View). The container's stylesheet matches the property.
    auto makeActionButton = [](const QString &text, QWidget *parentWidget) {
        auto *btn = new QPushButton(text, parentWidget);
        btn->setProperty("panelAction", true);
        btn->setCursor(Qt::PointingHandCursor);
        // Laid out by its own rect. QPushButton takes its layout margins once, in its
        // constructor, before the property above can match the rule; on macOS they keep
        // room for the native bezel, and two of these stacked in a layout overlapped.
        btn->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        return btn;
    };
    m_currentMeshSettingsArrow = makeArrowButton(RenderPass::CurrentMesh);
    arrowLayout->addWidget(m_currentMeshSettingsArrow);

    m_bboxSettingsArrow = makeArrowButton(RenderPass::BoundingBox);
    m_pointsSettingsArrow = makeArrowButton(RenderPass::Points);
    m_edgesSettingsArrow = makeArrowButton(RenderPass::Edges);
    m_wireSettingsArrow = makeArrowButton(RenderPass::Wireframe);
    m_fillSettingsArrow = makeArrowButton(RenderPass::Fill);
    m_selectionSettingsArrow = makeArrowButton(RenderPass::Selection);
    m_qualityHistogramSettingsArrow = makeArrowButton(RenderPass::QualityHistogram);
    m_clipPlaneSettingsArrow = makeArrowButton(RenderPass::ClipPlane);
    arrowLayout->addWidget(m_bboxSettingsArrow);
    arrowLayout->addWidget(m_pointsSettingsArrow);
    arrowLayout->addWidget(m_edgesSettingsArrow);
    arrowLayout->addWidget(m_wireSettingsArrow);
    arrowLayout->addWidget(m_fillSettingsArrow);
    arrowLayout->addWidget(m_selectionSettingsArrow);
    m_normalsDecoratorsSettingsArrow = makeArrowButton(RenderPass::DecoratorNormals);
    arrowLayout->addWidget(m_normalsDecoratorsSettingsArrow);
    m_boundaryDecoratorsSettingsArrow = makeArrowButton(RenderPass::DecoratorBoundary);
    arrowLayout->addWidget(m_boundaryDecoratorsSettingsArrow);
    arrowLayout->addWidget(m_qualityHistogramSettingsArrow);
    arrowLayout->addWidget(m_clipPlaneSettingsArrow);

    m_settingsContainer = new QFrame(this);
    m_settingsContainer->setVisible(false);
    m_settingsContainer->setObjectName(QStringLiteral("settingsContainer"));
    applySettingsContainerStyle();

    auto *settingsContainerLayout = new QVBoxLayout(m_settingsContainer);
    settingsContainerLayout->setContentsMargins(4, 4, 4, 4);
    settingsContainerLayout->setSpacing(2);

    // The panel's title, and one "Apply to all" shared by every per-layer page. Sharing the
    // title's line costs that button no height of its own; syncRenderPassUiState() keeps
    // both in step with the page on show.
    auto *titleRow = new QHBoxLayout();
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->setSpacing(4);
    m_settingsTitleLabel = new QLabel(m_settingsContainer);
    m_settingsTitleLabel->setObjectName(QStringLiteral("settingsTitle"));
    titleRow->addWidget(m_settingsTitleLabel, 1);
    m_applyToAllButton = makeActionButton(tr("Apply to all"), m_settingsContainer);
    connect(m_applyToAllButton, &QPushButton::clicked, this, [this]() {
        emit applyToAllMeshesRequested(m_meshSettings, m_globalSettings.currentPass);
    });
    // Keeps its height while hidden on the view-wide pages, so the title line is the same
    // on every page instead of shifting the form by a few pixels.
    QSizePolicy applyToAllPolicy = m_applyToAllButton->sizePolicy();
    applyToAllPolicy.setRetainSizeWhenHidden(true);
    m_applyToAllButton->setSizePolicy(applyToAllPolicy);
    titleRow->addWidget(m_applyToAllButton);
    settingsContainerLayout->addLayout(titleRow);

    m_settingsStack = new CurrentPageStackedWidget(m_settingsContainer);
    settingsContainerLayout->addWidget(m_settingsStack);

    auto *currentMeshPage = new QWidget(m_settingsStack);
    auto *currentMeshLayout = new QVBoxLayout(currentMeshPage);
    currentMeshLayout->setContentsMargins(0, 0, 0, 0);
    currentMeshLayout->setSpacing(2);
    m_viewerSettingsStack = new CurrentPageStackedWidget(currentMeshPage);
    currentMeshLayout->addWidget(m_viewerSettingsStack);

    auto *viewer3dPage = new QWidget(m_viewerSettingsStack);
    auto *viewer3dLayout = new QVBoxLayout(viewer3dPage);
    viewer3dLayout->setContentsMargins(0, 0, 0, 0);
    viewer3dLayout->setSpacing(2);
    auto *currentMeshForm = new QFormLayout();
    currentMeshForm->setContentsMargins(0, 0, 0, 0);
    currentMeshForm->setHorizontalSpacing(6);
    currentMeshForm->setVerticalSpacing(1);
    currentMeshForm->setLabelAlignment(kSettingsLabelAlignment);
    m_currentMeshHighlightCheck = new QCheckBox(viewer3dPage);
    m_currentMeshHighlightCheck->setChecked(m_globalSettings.highlightCurrentMesh);
    m_currentMeshHighlightCheck->setToolTip(
        tr("Outline the current layer. Drawn only when several layers share the view: not "
           "with a single layer, and not in the layer grid, where each has a tile of its own."));
    m_showTrackballGizmoCheck = new QCheckBox(viewer3dPage);
    m_showTrackballGizmoCheck->setChecked(m_globalSettings.showTrackballGizmo);
    m_showAxisGizmoCheck = new QCheckBox(viewer3dPage);
    m_showAxisGizmoCheck->setChecked(m_globalSettings.showAxisGizmo);
    m_currentMeshOutlineColorButton = makeColorButton(viewer3dPage);
    m_sceneBackgroundTopColorButton = makeColorButton(viewer3dPage);
    m_sceneBackgroundBottomColorButton = makeColorButton(viewer3dPage);
    m_currentMeshOutlineWidthSpin = new QDoubleSpinBox(viewer3dPage);
    m_currentMeshDilateRadiusSpin = new QDoubleSpinBox(viewer3dPage);
    m_currentMeshErodeRadiusSpin = new QDoubleSpinBox(viewer3dPage);
    m_currentMeshDebugViewCombo = new QComboBox(viewer3dPage);
    m_currentMeshOutlineWidthSpin->setRange(1.0, 8.0);
    m_currentMeshOutlineWidthSpin->setSingleStep(0.5);
    m_currentMeshOutlineWidthSpin->setDecimals(1);
    m_currentMeshOutlineWidthSpin->setSuffix(tr(" px"));
    m_currentMeshOutlineWidthSpin->setValue(m_globalSettings.currentMeshOutlineWidth);
    m_currentMeshDilateRadiusSpin->setRange(0.0, 16.0);
    m_currentMeshDilateRadiusSpin->setSingleStep(0.5);
    m_currentMeshDilateRadiusSpin->setDecimals(1);
    m_currentMeshDilateRadiusSpin->setSuffix(tr(" px"));
    m_currentMeshDilateRadiusSpin->setValue(m_globalSettings.currentMeshDilateRadius);
    m_currentMeshErodeRadiusSpin->setRange(0.0, 16.0);
    m_currentMeshErodeRadiusSpin->setSingleStep(0.5);
    m_currentMeshErodeRadiusSpin->setDecimals(1);
    m_currentMeshErodeRadiusSpin->setSuffix(tr(" px"));
    m_currentMeshErodeRadiusSpin->setValue(m_globalSettings.currentMeshErodeRadius);
    m_currentMeshDebugViewCombo->addItem(
        tr("Outline"),
        static_cast<int>(CurrentMeshDebugView::Outline));
    m_currentMeshDebugViewCombo->addItem(
        tr("Full Mask"),
        static_cast<int>(CurrentMeshDebugView::FullMask));
    m_currentMeshDebugViewCombo->addItem(
        tr("Visible Mask"),
        static_cast<int>(CurrentMeshDebugView::VisibleMask));
    m_currentMeshDebugViewCombo->addItem(
        tr("Occluded Mask"),
        static_cast<int>(CurrentMeshDebugView::OccludedMask));
    m_currentMeshDebugViewCombo->addItem(
        tr("Dilated"),
        static_cast<int>(CurrentMeshDebugView::DilatedMask));
    m_currentMeshDebugViewCombo->addItem(
        tr("Eroded"),
        static_cast<int>(CurrentMeshDebugView::ErodedMask));
    // Names the thing it switches on. "Highlight" named neither what is highlighted nor
    // how, and sat directly above the outline's own colour and width.
    currentMeshForm->addRow(
        tr("Current layer outline"),
        makeCenteredFieldContainer(m_currentMeshHighlightCheck, viewer3dPage));
    currentMeshForm->addRow(
        tr("Trackball gizmo"),
        makeCenteredFieldContainer(m_showTrackballGizmoCheck, viewer3dPage));
    currentMeshForm->addRow(
        tr("Axis gizmo"),
        makeCenteredFieldContainer(m_showAxisGizmoCheck, viewer3dPage));
    // A reference for where the origin is and how big things are: a plane through the origin,
    // ruled in powers of ten, the two world axes in it drawn red (X), green (Y) and blue (Z).
    m_referenceGridCombo = new QComboBox(viewer3dPage);
    m_referenceGridCombo->addItem(tr("None"), static_cast<int>(ReferenceGrid::None));
    m_referenceGridCombo->addItem(tr("XY"), static_cast<int>(ReferenceGrid::XY));
    m_referenceGridCombo->addItem(tr("XZ"), static_cast<int>(ReferenceGrid::XZ));
    m_referenceGridCombo->setToolTip(
        tr("A grid through the origin, ruled in powers of ten, with the world axes in red (X), "
           "green (Y) and blue (Z): a reference for where the origin is and how big things are. "
           "XY is the floor of a scene that stands on Z, XZ of one that stands on Y. An "
           "orthographic view looking straight down an axis always shows the plane across its "
           "line of sight instead, so there is something to measure with."));
    currentMeshForm->addRow(tr("Reference grid"), m_referenceGridCombo);
    m_showViewCamerasCheck = new QCheckBox(viewer3dPage);
    m_showViewCamerasCheck->setChecked(m_globalSettings.showViewCameras);
    currentMeshForm->addRow(
        tr("Show View Cameras"),
        makeCenteredFieldContainer(m_showViewCamerasCheck, viewer3dPage));
    m_showRasterCamerasCheck = new QCheckBox(viewer3dPage);
    m_showRasterCamerasCheck->setChecked(m_globalSettings.showRasterCameras);
    m_showRasterCamerasCheck->setToolTip(
        tr("Draw each visible raster's camera as its frustum; a click on one makes that raster "
           "current. Hiding a raster in the layer panel hides its camera alone."));
    currentMeshForm->addRow(
        tr("Show Raster Cameras"),
        makeCenteredFieldContainer(m_showRasterCamerasCheck, viewer3dPage));
    // How the layer grid is arranged. These matter only while the grid is on, but they live
    // with the other view settings rather than appearing and disappearing with it.
    m_gridTileShapeCombo = new QComboBox(viewer3dPage);
    m_gridTileShapeCombo->addItem(tr("Square"), static_cast<int>(GridTileShape::Square));
    m_gridTileShapeCombo->addItem(tr("Match window"), static_cast<int>(GridTileShape::MatchWindow));
    // "Match snapshot" is not offered here: on screen it is the same as the window, and it
    // only means something in the snapshot dialog, which has it.
    m_gridTileShapeCombo->setToolTip(
        tr("The shape the layer grid aims for in each tile, which decides how many columns and "
           "rows it uses. Square suits most meshes; Match window gives tiles the window's own "
           "shape."));
    m_gridLastRowCombo = new QComboBox(viewer3dPage);
    m_gridLastRowCombo->addItem(tr("Left"), static_cast<int>(ViewGridLayout::RowAlignment::Left));
    m_gridLastRowCombo->addItem(tr("Center"), static_cast<int>(ViewGridLayout::RowAlignment::Center));
    m_gridLastRowCombo->addItem(tr("Right"), static_cast<int>(ViewGridLayout::RowAlignment::Right));
    m_gridLastRowCombo->setToolTip(
        tr("Where the last row of the layer grid sits when it has fewer tiles than the others."));
    m_gridCaptionsCheck = new QCheckBox(viewer3dPage);
    m_gridCaptionsCheck->setChecked(m_globalSettings.showGridCaptions);
    m_gridCaptionsCheck->setToolTip(tr("Name each tile of the layer grid, on screen and in snapshots."));
    currentMeshForm->addRow(
        tr("Grid captions"), makeCenteredFieldContainer(m_gridCaptionsCheck, viewer3dPage));
    currentMeshForm->addRow(tr("Grid tile ratio"), m_gridTileShapeCombo);
    currentMeshForm->addRow(tr("Grid last row"), m_gridLastRowCombo);
    currentMeshForm->addRow(
        tr("Outline color"),
        makeCenteredFieldContainer(m_currentMeshOutlineColorButton, viewer3dPage));
    currentMeshForm->addRow(tr("Outline width"), m_currentMeshOutlineWidthSpin);
    currentMeshForm->addRow(tr("Dilate"), m_currentMeshDilateRadiusSpin);
    currentMeshForm->addRow(tr("Erode"), m_currentMeshErodeRadiusSpin);
    currentMeshForm->addRow(tr("Debug view"), m_currentMeshDebugViewCombo);
    m_sceneBackgroundCombo = new QComboBox(viewer3dPage);
    m_sceneBackgroundCombo->addItem(tr("Gradient"), static_cast<int>(SceneBackground::Gradient));
    m_sceneBackgroundCombo->addItem(tr("Environment"), static_cast<int>(SceneBackground::Environment));
    m_sceneBackgroundCombo->addItem(
        tr("Environment, blurred"), static_cast<int>(SceneBackground::EnvironmentBlurred));
    m_sceneBackgroundCombo->setToolTip(
        tr("What is drawn behind the scene: a two-color gradient, or an environment map "
           "as seen from the camera, sharp or blurred."));
    currentMeshForm->addRow(tr("Background"), m_sceneBackgroundCombo);
    currentMeshForm->addRow(
        tr("Bg top"),
        makeCenteredFieldContainer(m_sceneBackgroundTopColorButton, viewer3dPage));
    currentMeshForm->addRow(
        tr("Bg bottom"),
        makeCenteredFieldContainer(m_sceneBackgroundBottomColorButton, viewer3dPage));
    m_environmentCombo = new QComboBox(viewer3dPage);
    m_environmentCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_environmentCombo->setMinimumContentsLength(8);
    auto *addEnvironmentButton = new QToolButton(viewer3dPage);
    addEnvironmentButton->setText(tr("Add..."));
    addEnvironmentButton->setToolTip(
        tr("Add an environment map: a Radiance .hdr file, equirectangular or an angular light "
           "probe. It is copied into your environments folder."));
    auto *showEnvironmentFolderButton = new QToolButton(viewer3dPage);
    showEnvironmentFolderButton->setText(tr("Folder"));
    showEnvironmentFolderButton->setToolTip(
        tr("Show the folder of your environment maps. Maps put there by hand are listed the "
           "next time MeshLab starts."));
    m_environmentRow = new QWidget(viewer3dPage);
    auto *environmentRowLayout = new QHBoxLayout(m_environmentRow);
    environmentRowLayout->setContentsMargins(0, 0, 0, 0);
    environmentRowLayout->setSpacing(2);
    environmentRowLayout->addWidget(m_environmentCombo, 1);
    environmentRowLayout->addWidget(addEnvironmentButton);
    environmentRowLayout->addWidget(showEnvironmentFolderButton);
    currentMeshForm->addRow(tr("Environment"), m_environmentRow);
    // The orientation is a full 3D turn, set by dragging in the view; the panel only resets it.
    m_environmentResetButton = new QToolButton(viewer3dPage);
    m_environmentResetButton->setText(tr("Reset"));
    m_environmentResetButton->setToolTip(
        tr("Turn the environment back to its upright orientation. Ctrl+Shift drag in the view "
           "turns it, as it turns the light, when the current layer is drawn with the PBR "
           "material (with Alt otherwise). It is fixed to the scene, so it also turns with the "
           "trackball."));
    connect(m_environmentResetButton, &QToolButton::clicked, this, [this] {
        if (m_globalSettings.environmentOrientation.isIdentity())
            return;
        m_globalSettings.environmentOrientation = QQuaternion();
        emit globalSettingsChanged(m_globalSettings);
    });
    currentMeshForm->addRow(tr("Orientation"), m_environmentResetButton);
    m_environmentExposureSpin = new QDoubleSpinBox(viewer3dPage);
    m_environmentExposureSpin->setRange(-10.0, 10.0);
    m_environmentExposureSpin->setSingleStep(0.25);
    m_environmentExposureSpin->setDecimals(2);
    m_environmentExposureSpin->setSuffix(tr(" EV"));
    m_environmentExposureSpin->setValue(m_globalSettings.environmentExposure);
    m_environmentExposureSpin->setToolTip(
        tr("Brightens or darkens the environment background and the PBR material, in stops: "
           "+1 doubles them."));
    currentMeshForm->addRow(tr("Exposure"), m_environmentExposureSpin);
    m_environmentIntensitySpin = new QDoubleSpinBox(viewer3dPage);
    m_environmentIntensitySpin->setRange(0.0, 10.0);
    m_environmentIntensitySpin->setSingleStep(0.1);
    m_environmentIntensitySpin->setDecimals(2);
    m_environmentIntensitySpin->setValue(m_globalSettings.environmentIntensity);
    m_environmentIntensitySpin->setToolTip(
        tr("How strongly the environment lights the PBR material; 1 as it was captured."));
    currentMeshForm->addRow(tr("Env. light"), m_environmentIntensitySpin);
    m_headlightIntensitySpin = new QDoubleSpinBox(viewer3dPage);
    m_headlightIntensitySpin->setRange(0.0, 10.0);
    m_headlightIntensitySpin->setSingleStep(0.1);
    m_headlightIntensitySpin->setDecimals(2);
    m_headlightIntensitySpin->setValue(m_globalSettings.headlightIntensity);
    m_headlightIntensitySpin->setToolTip(
        tr("A directional light added to the environment on the PBR material, from the light "
           "direction (Ctrl+Shift+Alt drag). 1 lights a white surface facing it as much as a "
           "uniform environment does."));
    currentMeshForm->addRow(tr("Headlight"), m_headlightIntensitySpin);
    m_viewer3dForm = currentMeshForm;
    refillEnvironmentCombo();
    connect(addEnvironmentButton, &QToolButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Add Environment Map"), FileDialogDirectory::startingDirectory(QStringLiteral("environment")),
            tr("Radiance HDR images (*.hdr)"));
        if (path.isEmpty())
            return;
        FileDialogDirectory::remember(QStringLiteral("environment"), path);
        QString error;
        const QString id = EnvironmentRegistry::instance().addFile(path, &error);
        if (id.isEmpty()) {
            QMessageBox::warning(this, tr("Add Environment Map"), error);
            return;
        }
        m_globalSettings.environmentId = id;
        if (m_globalSettings.sceneBackground == SceneBackground::Gradient)
            m_globalSettings.sceneBackground = SceneBackground::Environment;
        setGlobalSettings(m_globalSettings);
        emit globalSettingsChanged(m_globalSettings);
    });
    connect(showEnvironmentFolderButton, &QToolButton::clicked, this, [] {
        const QString dir = AssetFolders::userDir(QStringLiteral("environments"));
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    connect(m_environmentCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const QString id = m_environmentCombo->itemData(idx).toString();
        if (id.isEmpty() || id == m_globalSettings.environmentId)
            return;
        m_globalSettings.environmentId = id;
        emit globalSettingsChanged(m_globalSettings);
    });
    syncSceneBackgroundRows();

    applyUniformFormRowHeights(currentMeshForm);
    // The outline's tuning rows are for developing it, so they appear only when asked for
    // (view.showDebugOptions). Hidden, they keep their values and still apply.
    const auto applyDebugRowsVisibility = [this, currentMeshForm] {
        const bool show =
            Preferences::instance().boolValue(QStringLiteral("view.showDebugOptions"));
        for (QWidget *field : { static_cast<QWidget *>(m_currentMeshOutlineWidthSpin),
                                static_cast<QWidget *>(m_currentMeshDilateRadiusSpin),
                                static_cast<QWidget *>(m_currentMeshErodeRadiusSpin),
                                static_cast<QWidget *>(m_currentMeshDebugViewCombo) })
            currentMeshForm->setRowVisible(field, show);
    };
    applyDebugRowsVisibility();
    connect(&Preferences::instance(), &Preferences::changed, this,
            [this, applyDebugRowsVisibility](const QString &id) {
        if (id != QLatin1String("view.showDebugOptions"))
            return;
        applyDebugRowsVisibility();
        // The panel was sized for the rows it had; without this it keeps that height and
        // squeezes the new ones in.
        updateSettingsPanelGeometry();
    });
    viewer3dLayout->addLayout(currentMeshForm);
    m_viewerSettingsStack->addWidget(viewer3dPage);

    // Page 1 of m_viewerSettingsStack is no longer used for UV options;
    // UV fill options live in the dedicated UV fill page of m_settingsStack instead.
    m_viewerSettingsStack->addWidget(new QWidget(m_viewerSettingsStack));

    m_settingsStack->addWidget(currentMeshPage);

    auto *normalDecoratorsPage = new QWidget(m_settingsStack);
    auto *normalDecoratorsLayout = new QVBoxLayout(normalDecoratorsPage);
    normalDecoratorsLayout->setContentsMargins(0, 0, 0, 0);
    normalDecoratorsLayout->setSpacing(2);
    auto *normalDecoratorsForm = new QFormLayout();
    normalDecoratorsForm->setContentsMargins(0, 0, 0, 0);
    normalDecoratorsForm->setHorizontalSpacing(6);
    normalDecoratorsForm->setVerticalSpacing(1);
    normalDecoratorsForm->setLabelAlignment(kSettingsLabelAlignment);
    m_decoratorVertexNormalsCheck = new QCheckBox(normalDecoratorsPage);
    m_decoratorFaceNormalsCheck = new QCheckBox(normalDecoratorsPage);
    m_decoratorCurvatureDirCheck = new QCheckBox(normalDecoratorsPage);
    m_decoratorBoundaryEdgesCheck = new QCheckBox(normalDecoratorsPage);
    m_decoratorTextureSeamsCheck = new QCheckBox(normalDecoratorsPage);
    m_decoratorVertexNormalsCheck->setChecked(m_meshSettings.decoratorVertexNormals);
    m_decoratorFaceNormalsCheck->setChecked(m_meshSettings.decoratorFaceNormals);
    m_decoratorCurvatureDirCheck->setChecked(m_meshSettings.decoratorCurvatureDir);
    m_decoratorBoundaryEdgesCheck->setChecked(m_meshSettings.decoratorBoundaryEdges);
    m_decoratorTextureSeamsCheck->setChecked(m_meshSettings.decoratorTextureSeams);
    m_decoratorVertexNormalColorButton = makeColorButton(normalDecoratorsPage);
    m_decoratorFaceNormalColorButton = makeColorButton(normalDecoratorsPage);
    m_decoratorCurvatureDirPD1ColorButton = makeColorButton(normalDecoratorsPage);
    m_decoratorCurvatureDirPD2ColorButton = makeColorButton(normalDecoratorsPage);
    m_decoratorBoundaryEdgeColorButton = makeColorButton(normalDecoratorsPage);
    m_decoratorTextureSeamColorButton = makeColorButton(normalDecoratorsPage);
    normalDecoratorsForm->addRow(
        tr("Vertex normals"),
        makeCenteredFieldContainer(m_decoratorVertexNormalsCheck, normalDecoratorsPage));
    normalDecoratorsForm->addRow(
        tr("Vertex normal color"),
        makeCenteredFieldContainer(m_decoratorVertexNormalColorButton, normalDecoratorsPage));
    normalDecoratorsForm->addRow(
        tr("Face normals"),
        makeCenteredFieldContainer(m_decoratorFaceNormalsCheck, normalDecoratorsPage));
    normalDecoratorsForm->addRow(
        tr("Face normal color"),
        makeCenteredFieldContainer(m_decoratorFaceNormalColorButton, normalDecoratorsPage));
    normalDecoratorsForm->addRow(
        tr("Curvature directions"),
        makeCenteredFieldContainer(m_decoratorCurvatureDirCheck, normalDecoratorsPage));
    normalDecoratorsForm->addRow(
        tr("Curv. max dir color"),
        makeCenteredFieldContainer(m_decoratorCurvatureDirPD1ColorButton, normalDecoratorsPage));
    normalDecoratorsForm->addRow(
        tr("Curv. min dir color"),
        makeCenteredFieldContainer(m_decoratorCurvatureDirPD2ColorButton, normalDecoratorsPage));
    applyUniformFormRowHeights(normalDecoratorsForm);
    normalDecoratorsLayout->addLayout(normalDecoratorsForm);
    m_settingsStack->addWidget(normalDecoratorsPage);

    auto *boundaryDecoratorsPage = new QWidget(m_settingsStack);
    auto *boundaryDecoratorsLayout = new QVBoxLayout(boundaryDecoratorsPage);
    boundaryDecoratorsLayout->setContentsMargins(0, 0, 0, 0);
    boundaryDecoratorsLayout->setSpacing(2);
    auto *boundaryDecoratorsForm = new QFormLayout();
    boundaryDecoratorsForm->setContentsMargins(0, 0, 0, 0);
    boundaryDecoratorsForm->setHorizontalSpacing(6);
    boundaryDecoratorsForm->setVerticalSpacing(1);
    boundaryDecoratorsForm->setLabelAlignment(kSettingsLabelAlignment);
    m_decoratorBoundaryWidthSpin = new QDoubleSpinBox(boundaryDecoratorsPage);
    m_decoratorBoundaryWidthSpin->setRange(0.5, 64.0);
    m_decoratorBoundaryWidthSpin->setSingleStep(0.5);
    m_decoratorBoundaryWidthSpin->setDecimals(1);
    m_decoratorBoundaryWidthSpin->setSuffix(tr(" px"));
    m_decoratorBoundaryWidthSpin->setValue(m_meshSettings.decoratorBoundaryWidth);
    m_decoratorNonManifoldEdgesCheck = new QCheckBox(boundaryDecoratorsPage);
    m_decoratorNonManifoldEdgesCheck->setChecked(m_meshSettings.decoratorNonManifoldEdges);
    m_decoratorNonManifoldEdgeColorButton = makeColorButton(boundaryDecoratorsPage);
    m_decoratorNonManifoldVerticesCheck = new QCheckBox(boundaryDecoratorsPage);
    m_decoratorNonManifoldVerticesCheck->setChecked(m_meshSettings.decoratorNonManifoldVertices);
    m_decoratorNonManifoldVertexColorButton = makeColorButton(boundaryDecoratorsPage);
    m_decoratorInfoCheck = new QCheckBox(boundaryDecoratorsPage);
    m_decoratorInfoCheck->setChecked(m_globalSettings.showDecoratorInfo);
    boundaryDecoratorsForm->addRow(
        tr("Boundary edges"),
        makeCenteredFieldContainer(m_decoratorBoundaryEdgesCheck, boundaryDecoratorsPage));
    boundaryDecoratorsForm->addRow(
        tr("Boundary edge color"),
        makeCenteredFieldContainer(m_decoratorBoundaryEdgeColorButton, boundaryDecoratorsPage));
    boundaryDecoratorsForm->addRow(
        tr("Texture seams"),
        makeCenteredFieldContainer(m_decoratorTextureSeamsCheck, boundaryDecoratorsPage));
    boundaryDecoratorsForm->addRow(
        tr("Texture seam color"),
        makeCenteredFieldContainer(m_decoratorTextureSeamColorButton, boundaryDecoratorsPage));
    boundaryDecoratorsForm->addRow(
        tr("Non-manifold edges"),
        makeCenteredFieldContainer(m_decoratorNonManifoldEdgesCheck, boundaryDecoratorsPage));
    boundaryDecoratorsForm->addRow(
        tr("Non-manifold edge color"),
        makeCenteredFieldContainer(m_decoratorNonManifoldEdgeColorButton, boundaryDecoratorsPage));
    boundaryDecoratorsForm->addRow(
        tr("Non-manifold vertices"),
        makeCenteredFieldContainer(m_decoratorNonManifoldVerticesCheck, boundaryDecoratorsPage));
    boundaryDecoratorsForm->addRow(
        tr("Non-manifold vertex color"),
        makeCenteredFieldContainer(m_decoratorNonManifoldVertexColorButton, boundaryDecoratorsPage));
    boundaryDecoratorsForm->addRow(tr("Line width"), m_decoratorBoundaryWidthSpin);
    boundaryDecoratorsForm->addRow(
        tr("Show info panel"),
        makeCenteredFieldContainer(m_decoratorInfoCheck, boundaryDecoratorsPage));
    applyUniformFormRowHeights(boundaryDecoratorsForm);
    boundaryDecoratorsLayout->addLayout(boundaryDecoratorsForm);
    m_settingsStack->addWidget(boundaryDecoratorsPage);

    auto *bboxPage = new QWidget(m_settingsStack);
    auto *bboxLayout = new QVBoxLayout(bboxPage);
    bboxLayout->setContentsMargins(0, 0, 0, 0);
    bboxLayout->setSpacing(2);
    auto *bboxForm = new QFormLayout();
    bboxForm->setContentsMargins(0, 0, 0, 0);
    bboxForm->setHorizontalSpacing(6);
    bboxForm->setVerticalSpacing(1);
    bboxForm->setLabelAlignment(kSettingsLabelAlignment);
    m_bboxStyleCombo = new QComboBox(bboxPage);
    m_bboxStyleCombo->addItem(tr("Box"), static_cast<int>(BoundingBoxStyle::Box));
    m_bboxStyleCombo->addItem(
        tr("Corner brackets"), static_cast<int>(BoundingBoxStyle::CornerBrackets));
    m_bboxColorButton = makeColorButton(bboxPage);
    m_bboxShowCornersCheck = new QCheckBox(bboxPage);
    m_bboxShowCornersCheck->setChecked(m_globalSettings.showBoundingBoxCorners);
    m_bboxShowDimensionsCheck = new QCheckBox(bboxPage);
    m_bboxShowDimensionsCheck->setChecked(m_globalSettings.showBoundingBoxDimensions);
    bboxForm->addRow(tr("Style"), m_bboxStyleCombo);
    bboxForm->addRow(
        tr("Wire color"),
        makeCenteredFieldContainer(m_bboxColorButton, bboxPage));
    bboxForm->addRow(
        tr("Show min/max corners"),
        makeCenteredFieldContainer(m_bboxShowCornersCheck, bboxPage));
    bboxForm->addRow(
        tr("Show X/Y/Z size"),
        makeCenteredFieldContainer(m_bboxShowDimensionsCheck, bboxPage));
    applyUniformFormRowHeights(bboxForm);
    bboxLayout->addLayout(bboxForm);
    m_settingsStack->addWidget(bboxPage);
    auto *pointsPage = new QWidget(m_settingsStack);
    auto *pointsLayout = new QVBoxLayout(pointsPage);
    pointsLayout->setContentsMargins(0, 0, 0, 0);
    pointsLayout->setSpacing(2);
    auto *pointsForm = new QFormLayout();
    pointsForm->setContentsMargins(0, 0, 0, 0);
    pointsForm->setHorizontalSpacing(6);
    pointsForm->setVerticalSpacing(1);
    pointsForm->setLabelAlignment(kSettingsLabelAlignment);
    m_pointsColorButton = makeColorButton(pointsPage);
    m_pointColorSourceCombo = new QComboBox(pointsPage);
    m_pointColorSourceCombo->addItem(tr("Constant"), static_cast<int>(PointColorSource::Constant));
    m_pointColorSourceCombo->addItem(tr("Per-Vertex"), static_cast<int>(PointColorSource::PerVertex));
    m_pointColorSourceCombo->addItem(
        tr("Per-Vertex Scalar"),
        static_cast<int>(PointColorSource::PerVertexQuality));
    m_pointSizeSpin = new QDoubleSpinBox(pointsPage);
    m_pointSizeSpin->setRange(1.0, 32.0);
    m_pointSizeSpin->setSingleStep(0.5);
    m_pointSizeSpin->setDecimals(1);
    m_pointSizeSpin->setSuffix(tr(" px"));
    m_pointSizeSpin->setValue(m_meshSettings.pointSize);
    m_pointObjectSpaceCheck = new QCheckBox(pointsPage);
    m_pointObjectSpaceCheck->setChecked(m_meshSettings.pointSizeObjectSpace);
    m_pointObjectSpaceCheck->setToolTip(
        tr("Size each point in the mesh's own units, so it shrinks with distance like the "
           "surface around it, instead of the same number of pixels everywhere. On screen a "
           "point is still kept between 1 and 64 pixels."));
    m_pointObjectSizeSpin = new QDoubleSpinBox(pointsPage);
    m_pointObjectSizeSpin->setRange(0.0, 1.0e9);
    m_pointObjectSizeSpin->setDecimals(6);
    m_pointObjectSizeSpin->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    m_pointObjectSizeSpin->setValue(m_meshSettings.pointObjectSize);
    m_pointObjectSizeSpin->setToolTip(
        tr("Point diameter in the mesh's units. It starts from an estimate of the spacing "
           "between the mesh's points."));
    m_pointLightingCheck = new QCheckBox(pointsPage);
    m_pointLightingCheck->setChecked(m_meshSettings.pointLighting);
    pointsForm->addRow(tr("Color source"), m_pointColorSourceCombo);
    pointsForm->addRow(
        tr("Point color"),
        makeCenteredFieldContainer(m_pointsColorButton, pointsPage));
    pointsForm->addRow(tr("Point size"), m_pointSizeSpin);
    pointsForm->addRow(
        tr("Object space size"),
        makeCenteredFieldContainer(m_pointObjectSpaceCheck, pointsPage));
    pointsForm->addRow(tr("Object size"), m_pointObjectSizeSpin);
    pointsForm->addRow(
        tr("Lighting"),
        makeCenteredFieldContainer(m_pointLightingCheck, pointsPage));
    m_pointRs = buildRadianceScalingRows(pointsForm, pointsPage);
    applyUniformFormRowHeights(pointsForm);
    pointsLayout->addLayout(pointsForm);
    m_settingsStack->addWidget(pointsPage);
    auto *edgesPage = new QWidget(m_settingsStack);
    auto *edgesLayout = new QVBoxLayout(edgesPage);
    edgesLayout->setContentsMargins(0, 0, 0, 0);
    edgesLayout->setSpacing(2);
    auto *edgesForm = new QFormLayout();
    edgesForm->setContentsMargins(0, 0, 0, 0);
    edgesForm->setHorizontalSpacing(6);
    edgesForm->setVerticalSpacing(1);
    edgesForm->setLabelAlignment(kSettingsLabelAlignment);
    m_edgeColorSourceCombo = new QComboBox(edgesPage);
    m_edgeColorSourceCombo->addItem(
        tr("Constant"), static_cast<int>(EdgeColorSource::Constant));
    m_edgeColorSourceCombo->addItem(
        tr("Per-Vertex"), static_cast<int>(EdgeColorSource::PerVertex));
    m_edgeColorSourceCombo->addItem(
        tr("Per-Edge"), static_cast<int>(EdgeColorSource::PerEdge));
    m_edgeColorSourceCombo->addItem(
        tr("Per-Vertex Scalar"), static_cast<int>(EdgeColorSource::PerVertexQuality));
    m_edgeColorSourceCombo->addItem(
        tr("Per-Edge Scalar"), static_cast<int>(EdgeColorSource::PerEdgeQuality));
    m_edgeSizeSpin = new QDoubleSpinBox(edgesPage);
    m_edgeSizeSpin->setRange(0.0, 100.0);
    m_edgeSizeSpin->setDecimals(1);
    m_edgeSizeSpin->setSingleStep(0.5);
    m_edgeSizeSpin->setPrefix(QStringLiteral("px "));
    m_edgeSizeSpin->setSuffix(QString());
    m_edgeSizeSpin->setValue(m_meshSettings.edgeSize);
    m_edgeColorButton = makeColorButton(edgesPage);
    edgesForm->addRow(tr("Color source"), m_edgeColorSourceCombo);
    edgesForm->addRow(
        tr("Edge color"),
        makeCenteredFieldContainer(m_edgeColorButton, edgesPage));
    edgesForm->addRow(tr("Edge size"), m_edgeSizeSpin);
    applyUniformFormRowHeights(edgesForm);
    edgesLayout->addLayout(edgesForm);
    m_settingsStack->addWidget(edgesPage);
    auto *wirePage = new QWidget(m_settingsStack);
    auto *wireLayout = new QVBoxLayout(wirePage);
    wireLayout->setContentsMargins(0, 0, 0, 0);
    wireLayout->setSpacing(2);
    auto *wireForm = new QFormLayout();
    wireForm->setContentsMargins(0, 0, 0, 0);
    wireForm->setHorizontalSpacing(6);
    wireForm->setVerticalSpacing(1);
    wireForm->setLabelAlignment(kSettingsLabelAlignment);
    m_wireColorButton = makeColorButton(wirePage);
    m_wireSizeSpin = new QDoubleSpinBox(wirePage);
    m_wireSizeSpin->setRange(0.5, 8.0);
    m_wireSizeSpin->setSingleStep(0.1);
    m_wireSizeSpin->setDecimals(1);
    m_wireSizeSpin->setSuffix(tr(" px"));
    m_wireSizeSpin->setValue(m_meshSettings.wireSize);
    m_wireBackfaceCullingCheck = new QCheckBox(wirePage);
    m_wireBackfaceCullingCheck->setChecked(m_meshSettings.wireBackfaceCulling);
    m_wireLightingCheck = new QCheckBox(wirePage);
    m_wireLightingCheck->setChecked(m_meshSettings.wireLighting);
    m_wireRespectFauxCheck = new QCheckBox(wirePage);
    m_wireRespectFauxCheck->setChecked(m_meshSettings.wireRespectFaux);
    wireForm->addRow(
        tr("Wire color"),
        makeCenteredFieldContainer(m_wireColorButton, wirePage));
    wireForm->addRow(tr("Wire width"), m_wireSizeSpin);
    wireForm->addRow(
        tr("Backface culling"),
        makeCenteredFieldContainer(m_wireBackfaceCullingCheck, wirePage));
    wireForm->addRow(
        tr("Lighting"),
        makeCenteredFieldContainer(m_wireLightingCheck, wirePage));
    wireForm->addRow(
        tr("Respect polygon edges"),
        makeCenteredFieldContainer(m_wireRespectFauxCheck, wirePage));
    applyUniformFormRowHeights(wireForm);
    wireLayout->addLayout(wireForm);
    m_settingsStack->addWidget(wirePage);
    auto *fillPage = new QWidget(m_settingsStack);
    auto *fillLayout = new QVBoxLayout(fillPage);
    fillLayout->setContentsMargins(0, 0, 0, 0);
    fillLayout->setSpacing(2);
    auto *fillForm = new QFormLayout();
    fillForm->setContentsMargins(0, 0, 0, 0);
    fillForm->setHorizontalSpacing(6);
    fillForm->setVerticalSpacing(1);
    fillForm->setLabelAlignment(kSettingsLabelAlignment);
    // Options of the fill pass rather than of a material: below both material pages, the same
    // rows whichever is shown, so that what they change in one they visibly change in the other.
    m_fillDisplayForm = new QFormLayout();
    m_fillDisplayForm->setContentsMargins(0, 4, 0, 0);
    m_fillDisplayForm->setHorizontalSpacing(6);
    m_fillDisplayForm->setVerticalSpacing(1);
    m_fillDisplayForm->setLabelAlignment(kSettingsLabelAlignment);
    m_fillMaterialCombo = new QComboBox(fillPage);
    m_fillMaterialCombo->addItem(tr("Plain"), static_cast<int>(FillMaterial::Plain));
    m_fillMaterialCombo->addItem(tr("PBR"), static_cast<int>(FillMaterial::Pbr));
    fillForm->addRow(tr("Material"), m_fillMaterialCombo);
    m_fillBackLightingCombo = new QComboBox(fillPage);
    m_fillBackLightingCombo->addItem(tr("Dimmed"), static_cast<int>(FillBackLighting::Dimmed));
    m_fillBackLightingCombo->addItem(tr("Same"), static_cast<int>(FillBackLighting::Same));
    m_fillBackLightingCombo->addItem(tr("Fancy"), static_cast<int>(FillBackLighting::Fancy));
    m_fillBackLightingCombo->setToolTip(
        tr("How the back of a surface is lit. Dimmed: at half the intensity of the front. Same: "
           "as the front. Fancy: as the front, in two tones, bluish and pinkish, so the side a "
           "surface shows can be read from its colour."));
    m_fillColorButton = makeColorButton(fillPage);
    m_fillColorSourceCombo = new QComboBox(fillPage);
    m_fillColorSourceCombo->addItem(tr("Constant"), static_cast<int>(FillColorSource::Constant));
    m_fillColorSourceCombo->addItem(tr("Per-Vertex"), static_cast<int>(FillColorSource::PerVertex));
    m_fillColorSourceCombo->addItem(tr("Per-Face"), static_cast<int>(FillColorSource::PerFace));
    m_fillColorSourceCombo->addItem(tr("Per-Mesh"), static_cast<int>(FillColorSource::PerMesh));
    m_fillColorSourceCombo->addItem(
        tr("Per-Vertex Scalar"),
        static_cast<int>(FillColorSource::PerVertexQuality));
    m_fillColorSourceCombo->addItem(
        tr("Per-Face Scalar"),
        static_cast<int>(FillColorSource::PerFaceQuality));
    m_fillColorSourceCombo->addItem(tr("Texture"), static_cast<int>(FillColorSource::Texture));
    m_fillShadingCombo = new QComboBox(fillPage);
    m_fillShadingCombo->addItem(tr("Smooth"), static_cast<int>(FillShading::Smooth));
    m_fillShadingCombo->addItem(tr("Flat"), static_cast<int>(FillShading::Flat));
    m_fillBackfaceCullingCheck = new QCheckBox(fillPage);
    m_fillBackfaceCullingCheck->setChecked(m_meshSettings.fillBackfaceCulling);
    m_fillLightingCheck = new QCheckBox(fillPage);
    m_fillLightingCheck->setChecked(m_meshSettings.fillLighting);
    m_fillTextureNearestCheck = new QCheckBox(fillPage);
    m_fillTextureNearestCheck->setChecked(m_meshSettings.fillTextureNearestSampling);
    m_fillOpacitySpin = new QDoubleSpinBox(fillPage);
    m_fillOpacitySpin->setRange(0.0, 1.0);
    m_fillOpacitySpin->setSingleStep(0.05);
    m_fillOpacitySpin->setDecimals(2);
    m_fillOpacitySpin->setValue(m_meshSettings.fillOpacity);
    m_fillOpacitySpin->setToolTip(
        tr("Below 1 the surface shows what is behind it: other layers, and its own hidden parts. "
           "Ctrl+wheel in the view and the slider of the layer's row set it too."));
    m_fillTransparencyCombo = new QComboBox(fillPage);
    m_fillTransparencyCombo->addItem(tr("Blend"), static_cast<int>(FillTransparency::Blend));
    m_fillTransparencyCombo->addItem(tr("Additive"), static_cast<int>(FillTransparency::Additive));
    m_fillTransparencyCombo->setToolTip(
        tr("How a surface below full opacity combines with what is behind it. Blend: laid over "
           "it, as tinted glass. Additive: added to it, brightening where layers pile up, as an "
           "x-ray."));
    m_fillDisplayForm->addRow(
        tr("Lighting"), makeCenteredFieldContainer(m_fillLightingCheck, fillPage));
    m_fillDisplayForm->addRow(tr("Back lighting"), m_fillBackLightingCombo);
    m_fillDisplayForm->addRow(
        tr("Opacity"), makeFieldRow({ m_fillOpacitySpin, m_fillTransparencyCombo }, fillPage));
    m_fillDisplayForm->addRow(
        tr("Backface culling"),
        makeCenteredFieldContainer(m_fillBackfaceCullingCheck, fillPage));
    m_fillDisplayForm->addRow(
        tr("Nearest texture sampling"),
        makeCenteredFieldContainer(m_fillTextureNearestCheck, fillPage));
    m_fillNormalScaleSpin = new QDoubleSpinBox(fillPage);
    m_fillNormalScaleSpin->setRange(-2.0, 2.0);
    m_fillNormalScaleSpin->setSingleStep(0.05);
    m_fillNormalScaleSpin->setDecimals(2);
    m_fillNormalScaleSpin->setValue(m_meshSettings.fillPbr.normalScale);
    m_fillOcclusionStrengthSpin = new QDoubleSpinBox(fillPage);
    m_fillOcclusionStrengthSpin->setRange(-2.0, 2.0);
    m_fillOcclusionStrengthSpin->setSingleStep(0.05);
    m_fillOcclusionStrengthSpin->setDecimals(2);
    m_fillOcclusionStrengthSpin->setValue(m_meshSettings.fillPbr.occlusionStrength);
    m_fillRoughnessFactorSpin = new QDoubleSpinBox(fillPage);
    m_fillRoughnessFactorSpin->setRange(0.0, 2.0);
    m_fillRoughnessFactorSpin->setSingleStep(0.05);
    m_fillRoughnessFactorSpin->setDecimals(2);
    m_fillRoughnessFactorSpin->setValue(m_meshSettings.fillPbr.roughnessFactor);
    m_fillPbrMetallicCombo = new QComboBox(fillPage);
    m_fillPbrMetallicCombo->addItem(tr("Value"), static_cast<int>(FillPbrTextureSource::Constant));
    m_fillPbrMetallicCombo->addItem(tr("Scalar"), static_cast<int>(FillPbrTextureSource::Scalar));
    m_fillPbrMetallicCombo->addItem(tr("Material"), static_cast<int>(FillPbrTextureSource::Texture));
    m_fillPbrMetallicCombo->setCurrentIndex(m_fillPbrMetallicCombo->findData(
        static_cast<int>(m_meshSettings.fillPbr.metallicSource)));
    m_fillPbrMetallicCombo->setToolTip(
        tr("Metallic: the value beside; the layer's scalar (clamped to 0-1) times it; or the "
           "file's material (its factor, or the blue of a glTF metallic-roughness image) times it."));
    m_fillMetallicFactorSpin = new QDoubleSpinBox(fillPage);
    m_fillMetallicFactorSpin->setRange(0.0, 1.0);
    m_fillMetallicFactorSpin->setSingleStep(0.05);
    m_fillMetallicFactorSpin->setDecimals(2);
    m_fillMetallicFactorSpin->setValue(m_meshSettings.fillPbr.metallicFactor);
    m_fillMetallicFactorSpin->setToolTip(
        tr("0 a dielectric (plastic, stone), 1 a metal, whose reflections take the albedo's color."));

    m_fillMaterialStack = new CurrentPageStackedWidget(fillPage);
    auto *fillPlainPage = new QWidget(m_fillMaterialStack);
    auto *fillPlainLayout = new QVBoxLayout(fillPlainPage);
    fillPlainLayout->setContentsMargins(0, 0, 0, 0);
    fillPlainLayout->setSpacing(2);
    m_fillPlainForm = new QFormLayout();
    m_fillPlainForm->setContentsMargins(0, 0, 0, 0);
    m_fillPlainForm->setHorizontalSpacing(6);
    m_fillPlainForm->setVerticalSpacing(1);
    m_fillPlainForm->setLabelAlignment(kSettingsLabelAlignment);
    m_fillPlainForm->addRow(tr("Color source"), m_fillColorSourceCombo);
    m_fillPlainTextureCombo = new QComboBox(fillPage);
    m_fillPlainForm->addRow(tr("Texture"), m_fillPlainTextureCombo);
    m_fillPlainForm->addRow(
        tr("Fill color"),
        makeCenteredFieldContainer(m_fillColorButton, fillPage));
    m_fillPlainForm->addRow(tr("Shading"), m_fillShadingCombo);
    m_fillRs = buildRadianceScalingRows(m_fillPlainForm, fillPage);
    applyUniformFormRowHeights(m_fillPlainForm);
    fillPlainLayout->addLayout(m_fillPlainForm);
    m_fillMaterialStack->addWidget(fillPlainPage);

    auto *fillPbrPage = new QWidget(m_fillMaterialStack);
    auto *fillPbrLayout = new QVBoxLayout(fillPbrPage);
    fillPbrLayout->setContentsMargins(0, 0, 0, 0);
    fillPbrLayout->setSpacing(2);
    auto *fillPbrForm = new QFormLayout();
    fillPbrForm->setContentsMargins(0, 0, 0, 0);
    fillPbrForm->setHorizontalSpacing(6);
    fillPbrForm->setVerticalSpacing(1);
    fillPbrForm->setLabelAlignment(kSettingsLabelAlignment);
    m_fillPbrShadingCombo = new QComboBox(fillPage);
    m_fillPbrShadingCombo->addItem(tr("Smooth"), static_cast<int>(FillShading::Smooth));
    m_fillPbrShadingCombo->addItem(tr("Flat"), static_cast<int>(FillShading::Flat));
    m_fillPbrAlbedoCombo = new QComboBox(fillPage);
    m_fillPbrNormalCombo = new QComboBox(fillPage);
    m_fillNormalSpaceCombo = new QComboBox(fillPage);
    m_fillNormalSpaceCombo->addItem(tr("Tangent"), static_cast<int>(FillPbrNormalMapSpace::Tangent));
    m_fillNormalSpaceCombo->addItem(tr("Object"), static_cast<int>(FillPbrNormalMapSpace::Object));
    m_fillPbrOcclusionCombo = new QComboBox(fillPage);
    m_fillPbrRoughnessCombo = new QComboBox(fillPage);
    rebuildFillPbrSourceCombos();
    m_fillPbrColorButton = makeColorButton(fillPage);
    // One row per input: where it comes from, then its number, which is the value itself for a
    // value or a color, and multiplies the texture, the material or the scalar otherwise.
    // Named for the widget test (tests/test_renderoverlaypanel.cpp) and for accessibility
    fillPage->setObjectName(QStringLiteral("fillPage"));
    m_fillPbrAlbedoCombo->setObjectName(QStringLiteral("pbrBaseColor"));
    m_fillPbrMetallicCombo->setObjectName(QStringLiteral("pbrMetallic"));
    m_fillPbrRoughnessCombo->setObjectName(QStringLiteral("pbrRoughness"));
    m_fillPbrOcclusionCombo->setObjectName(QStringLiteral("pbrOcclusion"));
    m_fillPbrNormalCombo->setObjectName(QStringLiteral("pbrNormal"));
    m_fillBackLightingCombo->setObjectName(QStringLiteral("fillBackLighting"));
    m_fillPbrAlbedoCombo->setToolTip(
        tr("Base color: the color beside, the layer's per-vertex or per-face colors, or a texture."));
    m_fillPbrRoughnessCombo->setToolTip(
        tr("Roughness: the value beside, the layer's scalar (clamped to 0-1), or a texture; "
           "the value multiplies the scalar or the texture."));
    m_fillRoughnessFactorSpin->setToolTip(m_fillPbrRoughnessCombo->toolTip());
    m_fillPbrOcclusionCombo->setToolTip(
        tr("Ambient occlusion: none, the layer's scalar (clamped to 0-1), or a texture; the "
           "number beside is its strength."));
    m_fillOcclusionStrengthSpin->setToolTip(m_fillPbrOcclusionCombo->toolTip());
    m_fillPbrNormalCombo->setToolTip(
        tr("A normal map, its space (tangent or object) and its strength."));
    m_fillNormalScaleSpin->setToolTip(m_fillPbrNormalCombo->toolTip());
    m_fillNormalSpaceCombo->setToolTip(m_fillPbrNormalCombo->toolTip());
    fillPbrForm->addRow(
        tr("Base color"),
        makeFieldRow({ m_fillPbrAlbedoCombo, m_fillPbrColorButton }, fillPage));
    fillPbrForm->addRow(
        tr("Metallic"), makeFieldRow({ m_fillPbrMetallicCombo, m_fillMetallicFactorSpin }, fillPage));
    fillPbrForm->addRow(
        tr("Roughness"), makeFieldRow({ m_fillPbrRoughnessCombo, m_fillRoughnessFactorSpin }, fillPage));
    fillPbrForm->addRow(
        tr("Occlusion"), makeFieldRow({ m_fillPbrOcclusionCombo, m_fillOcclusionStrengthSpin }, fillPage));
    fillPbrForm->addRow(
        tr("Normal map"),
        makeFieldRow({ m_fillPbrNormalCombo, m_fillNormalSpaceCombo, m_fillNormalScaleSpin }, fillPage));
    fillPbrForm->addRow(tr("Shading"), m_fillPbrShadingCombo);
    applyUniformFormRowHeights(fillPbrForm);
    fillPbrLayout->addLayout(fillPbrForm);
    m_fillMaterialStack->addWidget(fillPbrPage);


    applyUniformFormRowHeights(fillForm);
    applyUniformFormRowHeights(m_fillDisplayForm);
    fillLayout->addLayout(fillForm);
    fillLayout->addWidget(m_fillMaterialStack);
    auto *fillSeparator = new QFrame(fillPage);
    fillSeparator->setFrameShape(QFrame::HLine);
    fillSeparator->setFrameShadow(QFrame::Sunken);
    fillLayout->addWidget(fillSeparator);
    fillLayout->addLayout(m_fillDisplayForm);
    m_settingsStack->addWidget(fillPage);

    auto *selectionPage = new QWidget(m_settingsStack);
    auto *selectionLayout = new QVBoxLayout(selectionPage);
    selectionLayout->setContentsMargins(0, 0, 0, 0);
    selectionLayout->setSpacing(2);
    auto *selectionForm = new QFormLayout();
    selectionForm->setContentsMargins(0, 0, 0, 0);
    selectionForm->setHorizontalSpacing(6);
    selectionForm->setVerticalSpacing(1);
    selectionForm->setLabelAlignment(kSettingsLabelAlignment);
    m_selectionShowVerticesCheck = new QCheckBox(selectionPage);
    m_selectionShowVerticesCheck->setChecked(m_meshSettings.showSelectionVertices);
    m_selectionShowFacesCheck = new QCheckBox(selectionPage);
    m_selectionShowFacesCheck->setChecked(m_meshSettings.showSelectionFaces);
    m_selectionShowEdgesCheck = new QCheckBox(selectionPage);
    m_selectionShowEdgesCheck->setChecked(m_meshSettings.showSelectionEdges);
    selectionForm->addRow(
        tr("Vertices"),
        makeCenteredFieldContainer(m_selectionShowVerticesCheck, selectionPage));
    m_selectionPointSizeSpin = new QDoubleSpinBox(selectionPage);
    m_selectionPointSizeSpin->setRange(1.0, 32.0);
    m_selectionPointSizeSpin->setSingleStep(1.0);
    m_selectionPointSizeSpin->setDecimals(1);
    m_selectionPointSizeSpin->setSuffix(tr(" px"));
    m_selectionPointSizeSpin->setValue(m_meshSettings.selectionPointSize);
    m_selectionPointSizeSpin->setToolTip(tr("Size of the squares that mark selected vertices"));
    selectionForm->addRow(tr("Vertex size"), m_selectionPointSizeSpin);
    selectionForm->addRow(
        tr("Edges"),
        makeCenteredFieldContainer(m_selectionShowEdgesCheck, selectionPage));
    selectionForm->addRow(
        tr("Faces"),
        makeCenteredFieldContainer(m_selectionShowFacesCheck, selectionPage));
    applyUniformFormRowHeights(selectionForm);
    selectionLayout->addLayout(selectionForm);
    m_settingsStack->addWidget(selectionPage);

    auto *histogramPage = new QWidget(m_settingsStack);
    auto *histogramLayout = new QVBoxLayout(histogramPage);
    histogramLayout->setContentsMargins(0, 0, 0, 0);
    histogramLayout->setSpacing(2);
    auto *histogramForm = new QFormLayout();
    histogramForm->setContentsMargins(0, 0, 0, 0);
    histogramForm->setHorizontalSpacing(6);
    histogramForm->setVerticalSpacing(1);
    histogramForm->setLabelAlignment(kSettingsLabelAlignment);
    m_qualityHistogramSourceCombo = new QComboBox(histogramPage);
    m_qualityHistogramSourceCombo->addItem(
        tr("Auto"), static_cast<int>(QualityHistogramSource::Auto));
    m_qualityHistogramSourceCombo->addItem(
        tr("Per-Vertex"), static_cast<int>(QualityHistogramSource::VertexQuality));
    m_qualityHistogramSourceCombo->addItem(
        tr("Per-Face"), static_cast<int>(QualityHistogramSource::FaceQuality));
    m_qualityHistogramSourceCombo->addItem(
        tr("Per-Edge"), static_cast<int>(QualityHistogramSource::EdgeQuality));
    histogramForm->addRow(tr("Source"), m_qualityHistogramSourceCombo);
    m_qualityHistogramColorMapCombo = new QComboBox(histogramPage);
    const ColorMapRegistry &colorMapRegistry = ColorMapRegistry::instance();
    const QStringList colorMapIds = colorMapRegistry.mapIds();
    for (const QString &id : colorMapIds)
        m_qualityHistogramColorMapCombo->addItem(colorMapRegistry.displayName(id), id);
    m_qualityHistogramColorMapCombo->addItem(tr("Constant"), QStringLiteral("constant"));
    if (m_qualityHistogramColorMapCombo->count() == 0)
        m_qualityHistogramColorMapCombo->addItem(tr("Rainbow"), QStringLiteral("rainbow"));
    int initialColorMapIndex = m_qualityHistogramColorMapCombo->findData(
        m_globalSettings.qualityHistogramColorMapId.trimmed().toLower());
    if (initialColorMapIndex < 0)
        initialColorMapIndex = m_qualityHistogramColorMapCombo->findData(
            colorMapRegistry.fallbackMapId());
    if (initialColorMapIndex < 0 && m_qualityHistogramColorMapCombo->count() > 0)
        initialColorMapIndex = 0;
    if (initialColorMapIndex >= 0) {
        m_qualityHistogramColorMapCombo->setCurrentIndex(initialColorMapIndex);
        m_globalSettings.qualityHistogramColorMapId =
            m_qualityHistogramColorMapCombo->itemData(initialColorMapIndex).toString();
    }
    histogramForm->addRow(tr("Color map"), m_qualityHistogramColorMapCombo);
    m_qualityHistogramInvertCheck = new QCheckBox(histogramPage);
    m_qualityHistogramInvertCheck->setChecked(m_globalSettings.qualityHistogramInvertColorMap);
    histogramForm->addRow(
        tr("Invert"),
        makeCenteredFieldContainer(m_qualityHistogramInvertCheck, histogramPage));
    m_qualityIsolinesCheck = new QCheckBox(histogramPage);
    m_qualityIsolinesCheck->setChecked(m_globalSettings.qualityIsolinesEnabled);
    histogramForm->addRow(
        tr("Isolines"),
        makeCenteredFieldContainer(m_qualityIsolinesCheck, histogramPage));
    m_qualityIsolineCountSpin = new QDoubleSpinBox(histogramPage);
    m_qualityIsolineCountSpin->setRange(1.0, 100.0);
    m_qualityIsolineCountSpin->setSingleStep(1.0);
    m_qualityIsolineCountSpin->setDecimals(0);
    m_qualityIsolineCountSpin->setValue(m_globalSettings.qualityIsolineCount);
    m_qualityIsolineCountSpin->setEnabled(m_globalSettings.qualityIsolinesEnabled);
    histogramForm->addRow(tr("Isoline count"), m_qualityIsolineCountSpin);
    m_qualityHistogramBinsSpin = new QDoubleSpinBox(histogramPage);
    m_qualityHistogramBinsSpin->setRange(4.0, 512.0);
    m_qualityHistogramBinsSpin->setSingleStep(1.0);
    m_qualityHistogramBinsSpin->setDecimals(0);
    m_qualityHistogramBinsSpin->setValue(m_globalSettings.qualityHistogramBins);
    histogramForm->addRow(tr("Bins"), m_qualityHistogramBinsSpin);
    m_qualityHistogramFixedRangeCheck = new QCheckBox(histogramPage);
    m_qualityHistogramFixedRangeCheck->setChecked(m_globalSettings.qualityHistogramFixedRange);
    histogramForm->addRow(
        tr("Fixed range"),
        makeCenteredFieldContainer(m_qualityHistogramFixedRangeCheck, histogramPage));
    m_qualityHistogramCenterOnZeroCheck = new QCheckBox(histogramPage);
    m_qualityHistogramCenterOnZeroCheck->setChecked(m_globalSettings.qualityHistogramCenterOnZero);
    m_qualityHistogramCenterOnZeroLabel = new QLabel(tr("Center on zero"), histogramPage);
    histogramForm->addRow(
        m_qualityHistogramCenterOnZeroLabel,
        makeCenteredFieldContainer(m_qualityHistogramCenterOnZeroCheck, histogramPage));
    m_qualityHistogramPercentileCropSpin = new QDoubleSpinBox(histogramPage);
    m_qualityHistogramPercentileCropSpin->setRange(0.0, 0.5);
    m_qualityHistogramPercentileCropSpin->setDecimals(4);
    m_qualityHistogramPercentileCropSpin->setSingleStep(0.001);
    m_qualityHistogramPercentileCropSpin->setValue(m_globalSettings.qualityHistogramPercentileCrop);
    m_qualityHistogramPercentileCropLabel = new QLabel(tr("Percentile crop"), histogramPage);
    histogramForm->addRow(m_qualityHistogramPercentileCropLabel, m_qualityHistogramPercentileCropSpin);
    m_qualityHistogramMinSpin = new QDoubleSpinBox(histogramPage);
    m_qualityHistogramMinSpin->setRange(-1e12, 1e12);
    m_qualityHistogramMinSpin->setDecimals(6);
    m_qualityHistogramMinSpin->setSingleStep(0.1);
    m_qualityHistogramMinSpin->setValue(m_globalSettings.qualityHistogramMin);
    m_qualityHistogramMinLabel = new QLabel(tr("Min"), histogramPage);
    histogramForm->addRow(m_qualityHistogramMinLabel, m_qualityHistogramMinSpin);
    m_qualityHistogramMaxSpin = new QDoubleSpinBox(histogramPage);
    m_qualityHistogramMaxSpin->setRange(-1e12, 1e12);
    m_qualityHistogramMaxSpin->setDecimals(6);
    m_qualityHistogramMaxSpin->setSingleStep(0.1);
    m_qualityHistogramMaxSpin->setValue(m_globalSettings.qualityHistogramMax);
    m_qualityHistogramMaxLabel = new QLabel(tr("Max"), histogramPage);
    histogramForm->addRow(m_qualityHistogramMaxLabel, m_qualityHistogramMaxSpin);
    m_qualityBakeVertexColorButton = makeActionButton(tr("Bake to Vertex Color"), histogramPage);
    m_qualityBakeVertexColorButton->setToolTip(
        tr("Bake the current per-vertex scalar color mapping into per-vertex colors. Isolines are ignored."));
    m_qualityHistogramForm = histogramForm;
    applyUniformFormRowHeights(histogramForm);
    histogramLayout->addLayout(histogramForm);
    // Below the form rather than in it, so it can line up with Apply to all on the right: on
    // macOS a form's field column never grows, so nothing inside it reaches the right edge.
    histogramLayout->addWidget(m_qualityBakeVertexColorButton, 0, Qt::AlignRight);
    m_settingsStack->addWidget(histogramPage);
    syncQualityHistogramUiState();

    // UV fill page (index 10): shown instead of the regular fill page when in UV mode.
    auto *uvFillPage = new QWidget(m_settingsStack);
    auto *uvFillLayout = new QVBoxLayout(uvFillPage);
    uvFillLayout->setContentsMargins(0, 0, 0, 0);
    uvFillLayout->setSpacing(2);
    auto *uvFillForm = new QFormLayout();
    uvFillForm->setContentsMargins(0, 0, 0, 0);
    uvFillForm->setHorizontalSpacing(6);
    uvFillForm->setVerticalSpacing(1);
    uvFillForm->setLabelAlignment(kSettingsLabelAlignment);
    m_uvFillColorSourceCombo = new QComboBox(uvFillPage);
    m_uvFillColorSourceCombo->addItem(tr("Constant"), static_cast<int>(FillColorSource::Constant));
    m_uvFillColorSourceCombo->addItem(tr("Per-Vertex"), static_cast<int>(FillColorSource::PerVertex));
    m_uvFillColorSourceCombo->addItem(tr("Per-Face"), static_cast<int>(FillColorSource::PerFace));
    m_uvFillColorSourceCombo->addItem(tr("Per-Mesh"), static_cast<int>(FillColorSource::PerMesh));
    m_uvFillColorSourceCombo->addItem(
        tr("Per-Vertex Scalar"),
        static_cast<int>(FillColorSource::PerVertexQuality));
    m_uvFillColorSourceCombo->addItem(
        tr("Per-Face Scalar"),
        static_cast<int>(FillColorSource::PerFaceQuality));
    m_uvFillColorSourceCombo->addItem(tr("Texture"), static_cast<int>(FillColorSource::Texture));
    uvFillForm->addRow(tr("Color source"), m_uvFillColorSourceCombo);
    m_uvFillColorButton = makeColorButton(uvFillPage);
    uvFillForm->addRow(tr("Fill color"), makeCenteredFieldContainer(m_uvFillColorButton, uvFillPage));
    m_uvTextureChannelCombo = new QComboBox(uvFillPage);
    m_uvTextureChannelCombo->addItems(
        { tr("Base color"), tr("Normal"), tr("Occlusion"), tr("Roughness") });
    uvFillForm->addRow(tr("Channel"), m_uvTextureChannelCombo);
    m_uvTextureNearestCheck = new QCheckBox(uvFillPage);
    m_uvTextureNearestCheck->setChecked(m_globalSettings.uvTextureNearestSampling);
    uvFillForm->addRow(
        tr("Nearest sampling"),
        makeCenteredFieldContainer(m_uvTextureNearestCheck, uvFillPage));
    m_uvShowFullTextureCheck = new QCheckBox(uvFillPage);
    m_uvShowFullTextureCheck->setChecked(m_globalSettings.uvShowFullTexture);
    uvFillForm->addRow(
        tr("Full texture"),
        makeCenteredFieldContainer(m_uvShowFullTextureCheck, uvFillPage));
    m_uvShowReferenceFrameCheck = new QCheckBox(uvFillPage);
    m_uvShowReferenceFrameCheck->setChecked(m_globalSettings.uvShowReferenceFrame);
    uvFillForm->addRow(
        tr("UV axis"),
        makeCenteredFieldContainer(m_uvShowReferenceFrameCheck, uvFillPage));
    applyUniformFormRowHeights(uvFillForm);
    uvFillLayout->addLayout(uvFillForm);
    m_settingsStack->addWidget(uvFillPage);  // index 10

    auto *clipPlanePage = new QWidget(m_settingsStack);
    auto *clipPlaneLayout = new QVBoxLayout(clipPlanePage);
    clipPlaneLayout->setContentsMargins(0, 0, 0, 0);
    clipPlaneLayout->setSpacing(2);
    auto *clipPlaneForm = new QFormLayout();
    clipPlaneForm->setContentsMargins(0, 0, 0, 0);
    clipPlaneForm->setHorizontalSpacing(6);
    clipPlaneForm->setVerticalSpacing(1);
    clipPlaneForm->setLabelAlignment(kSettingsLabelAlignment);

    m_clipPlaneAxisCombo = new QComboBox(clipPlanePage);
    m_clipPlaneAxisCombo->addItem(tr("View direction"), int(ClipPlaneAxis::View));
    m_clipPlaneAxisCombo->addItem(tr("X Axis"), int(ClipPlaneAxis::X));
    m_clipPlaneAxisCombo->addItem(tr("Y Axis"), int(ClipPlaneAxis::Y));
    m_clipPlaneAxisCombo->addItem(tr("Z Axis"), int(ClipPlaneAxis::Z));
    m_clipPlaneAxisCombo->addItem(tr("Custom"), int(ClipPlaneAxis::Custom));
    m_clipPlaneReferenceCombo = new QComboBox(clipPlanePage);
    m_clipPlaneReferenceCombo->addItem(
        tr("Bounding box center"), int(ClipPlaneReference::Center));
    m_clipPlaneReferenceCombo->addItem(tr("Origin"), int(ClipPlaneReference::Origin));
    m_clipPlaneReferenceCombo->addItem(tr("Bounding box min"), int(ClipPlaneReference::Min));
    m_clipPlaneReferenceCombo->addItem(tr("Bounding box max"), int(ClipPlaneReference::Max));
    m_clipPlaneOffsetSpin = new QDoubleSpinBox(clipPlanePage);
    // A fraction of the scene diagonal, so one range fits every scene.
    m_clipPlaneOffsetSpin->setRange(-1.0, 1.0);
    m_clipPlaneOffsetSpin->setSingleStep(0.01);
    m_clipPlaneOffsetSpin->setDecimals(3);
    m_clipPlaneOffsetSpin->setValue(m_globalSettings.clipPlaneOffset);
    m_clipPlaneFlippedCheck = new QCheckBox(clipPlanePage);
    m_clipPlaneFlippedCheck->setChecked(m_globalSettings.clipPlaneFlipped);
    m_clipPlaneShowPlaneCheck = new QCheckBox(clipPlanePage);
    m_clipPlaneShowPlaneCheck->setChecked(m_globalSettings.clipPlaneShowPlane);
    m_clipPlaneShowPlaneCheck->setToolTip(
        tr("The grid always appears while the plane is being moved. This keeps it up "
           "afterwards as well."));
    m_clipPlaneRimColorButton = makeColorButton(clipPlanePage);
    m_clipPlaneSolidCutCheck = new QCheckBox(clipPlanePage);
    m_clipPlaneSolidCutCheck->setChecked(m_globalSettings.clipPlaneSolidCut);
    m_clipPlaneSolidCutCheck->setToolTip(
        tr("Draw the cut as a solid face, lit like the surface. Exact for closed meshes; "
           "on an open one the face is left out wherever a view ray leaves the object "
           "through a hole."));
    m_clipPlaneSolidCutColorButton = makeColorButton(clipPlanePage);
    m_clipPlaneRimWidthSpin = new QDoubleSpinBox(clipPlanePage);
    m_clipPlaneRimWidthSpin->setRange(0.0, 12.0);
    m_clipPlaneRimWidthSpin->setSingleStep(0.5);
    m_clipPlaneRimWidthSpin->setDecimals(1);
    m_clipPlaneRimWidthSpin->setSuffix(tr(" px"));
    m_clipPlaneRimWidthSpin->setValue(m_globalSettings.clipPlaneRimWidth);
    m_clipPlaneFreezeButton = makeActionButton(tr("Freeze to View"), clipPlanePage);
    m_clipPlaneFreezeButton->setToolTip(
        tr("Keep the plane where it is now and stop it following the camera, so the "
           "scene can be orbited around the cut."));
    m_clipPlaneApplyButton = makeActionButton(tr("Trim Current Layer"), clipPlanePage);
    m_clipPlaneApplyButton->setToolTip(
        tr("Cut the current layer along this plane for real, and turn the clipping plane "
           "off. The result matches what the viewport is showing: the cut is closed when "
           "it is shown as solid, and only the current layer is trimmed. A layer of points "
           "loses the points behind the plane. Run Trim Surface by Plane or Trim Point Cloud "
           "by Plane from the Filters panel for the rest of the options."));

    clipPlaneForm->addRow(tr("Normal"), m_clipPlaneAxisCombo);
    clipPlaneForm->addRow(tr("Reference"), m_clipPlaneReferenceCombo);
    clipPlaneForm->addRow(tr("Offset"), m_clipPlaneOffsetSpin);
    clipPlaneForm->addRow(
        tr("Keep other side"),
        makeCenteredFieldContainer(m_clipPlaneFlippedCheck, clipPlanePage));
    clipPlaneForm->addRow(
        tr("Always show grid"),
        makeCenteredFieldContainer(m_clipPlaneShowPlaneCheck, clipPlanePage));
    clipPlaneForm->addRow(
        tr("Cut color"),
        makeCenteredFieldContainer(m_clipPlaneRimColorButton, clipPlanePage));
    clipPlaneForm->addRow(tr("Cut width"), m_clipPlaneRimWidthSpin);
    clipPlaneForm->addRow(
        tr("Show cut as solid"),
        makeCenteredFieldContainer(m_clipPlaneSolidCutCheck, clipPlanePage));
    clipPlaneForm->addRow(
        tr("Solid cut color"),
        makeCenteredFieldContainer(m_clipPlaneSolidCutColorButton, clipPlanePage));
    applyUniformFormRowHeights(clipPlaneForm);
    clipPlaneLayout->addLayout(clipPlaneForm);
    // Right-aligned below the form like the histogram's bake button, sharing one row.
    auto *clipPlaneActions = new QHBoxLayout();
    clipPlaneActions->setContentsMargins(0, 0, 0, 0);
    clipPlaneActions->setSpacing(4);
    clipPlaneActions->addStretch(1);
    clipPlaneActions->addWidget(m_clipPlaneFreezeButton);
    clipPlaneActions->addWidget(m_clipPlaneApplyButton);
    clipPlaneLayout->addLayout(clipPlaneActions);
    m_settingsStack->addWidget(clipPlanePage);  // index 11

    panelLayout->addWidget(m_settingsContainer);

    auto setGlobalField = [this](auto member, const auto &value, bool syncUi = false) {
        if (m_globalSettings.*member == value)
            return false;
        m_globalSettings.*member = value;
        if (syncUi)
            setGlobalSettings(m_globalSettings);
        emit globalSettingsChanged(m_globalSettings);
        return true;
    };
    auto setMeshField = [this](auto member, const auto &value, bool syncUi = false) {
        if (m_meshSettings.*member == value)
            return false;
        m_meshSettings.*member = value;
        if (syncUi)
            setMeshSettings(m_meshSettings);
        emit meshSettingsChanged(m_meshSettings);
        return true;
    };

    auto bindGlobalCheckBox = [this, setGlobalField](
                                QCheckBox *checkBox,
                                bool GlobalRenderSettings::*member,
                                bool syncUi = false) {
        connect(checkBox, &QCheckBox::toggled, this, [this, setGlobalField, member, syncUi](bool checked) {
            setGlobalField(member, checked, syncUi);
        });
        m_globalSyncers.push_back([this, checkBox, member] {
            QSignalBlocker blocker(checkBox);
            checkBox->setChecked(m_globalSettings.*member);
        });
    };
    auto bindMeshCheckBox = [this, setMeshField](
                                QCheckBox *checkBox,
                                bool PerMeshRenderSettings::*member,
                                bool syncUi = false) {
        connect(checkBox, &QCheckBox::toggled, this, [this, setMeshField, member, syncUi](bool checked) {
            setMeshField(member, checked, syncUi);
        });
        m_meshSyncers.push_back([this, checkBox, member] {
            QSignalBlocker blocker(checkBox);
            checkBox->setChecked(m_meshSettings.*member);
        });
    };

    auto bindGlobalToolToggle = [this, setGlobalField](
                                  QToolButton *button,
                                  bool GlobalRenderSettings::*member,
                                  bool syncUi = false) {
        connect(button, &QToolButton::toggled, this, [this, setGlobalField, member, syncUi](bool checked) {
            setGlobalField(member, checked, syncUi);
        });
        m_globalSyncers.push_back([this, button, member] {
            QSignalBlocker blocker(button);
            button->setChecked(m_globalSettings.*member);
        });
    };
    auto bindMeshToolToggle = [this, setMeshField](
                                  QToolButton *button,
                                  bool PerMeshRenderSettings::*member,
                                  bool syncUi = false) {
        connect(button, &QToolButton::toggled, this, [this, setMeshField, member, syncUi](bool checked) {
            setMeshField(member, checked, syncUi);
        });
        m_meshSyncers.push_back([this, button, member] {
            QSignalBlocker blocker(button);
            button->setChecked(m_meshSettings.*member);
        });
    };

    auto bindGlobalFloatSpin = [this, setGlobalField](
                                   QDoubleSpinBox *spin,
                                   float GlobalRenderSettings::*member) {
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, setGlobalField, member](double value) {
            setGlobalField(member, static_cast<float>(value));
        });
        m_globalSyncers.push_back([this, spin, member] {
            QSignalBlocker blocker(spin);
            spin->setValue(m_globalSettings.*member);
        });
    };
    auto bindMeshFloatSpin = [this, setMeshField](
                                 QDoubleSpinBox *spin,
                                 float PerMeshRenderSettings::*member) {
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, setMeshField, member](double value) {
            setMeshField(member, static_cast<float>(value));
        });
        m_meshSyncers.push_back([this, spin, member] {
            QSignalBlocker blocker(spin);
            spin->setValue(m_meshSettings.*member);
        });
    };

    auto bindGlobalEnumCombo = [this, setGlobalField](QComboBox *combo, auto member) {
        using EnumType = std::decay_t<decltype(m_globalSettings.*member)>;
        connect(
            combo,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this,
            [this, setGlobalField, combo, member](int idx) {
                const QVariant data = combo->itemData(idx);
                if (!data.isValid())
                    return;
                setGlobalField(member, static_cast<EnumType>(data.toInt()));
            });
        m_globalSyncers.push_back([this, combo, member] {
            const int wanted = static_cast<int>(m_globalSettings.*member);
            QSignalBlocker blocker(combo);
            for (int i = 0; i < combo->count(); ++i) {
                if (combo->itemData(i).toInt() == wanted) {
                    combo->setCurrentIndex(i);
                    break;
                }
            }
        });
    };
    auto bindMeshEnumCombo = [this, setMeshField](QComboBox *combo, auto member) {
        using EnumType = std::decay_t<decltype(m_meshSettings.*member)>;
        connect(
            combo,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this,
            [this, setMeshField, combo, member](int idx) {
                const QVariant data = combo->itemData(idx);
                if (!data.isValid())
                    return;
                setMeshField(member, static_cast<EnumType>(data.toInt()));
            });
        m_meshSyncers.push_back([this, combo, member] {
            const int wanted = static_cast<int>(m_meshSettings.*member);
            QSignalBlocker blocker(combo);
            for (int i = 0; i < combo->count(); ++i) {
                if (combo->itemData(i).toInt() == wanted) {
                    combo->setCurrentIndex(i);
                    break;
                }
            }
        });
    };

    auto bindGlobalColorButton = [this, setGlobalField](
                                   QPushButton *button,
                                   QColor GlobalRenderSettings::*member,
                                   const QString &dialogTitle,
                                   QColorDialog::ColorDialogOptions options = {}) {
        connect(button, &QPushButton::clicked, this, [this, setGlobalField, button, member, dialogTitle, options]() {
            const QColor picked =
                QColorDialog::getColor(m_globalSettings.*member, this, dialogTitle, options);
            if (!picked.isValid())
                return;
            if (setGlobalField(member, picked))
                updateColorButtonStyle(button, picked);
        });
        m_globalSyncers.push_back([this, button, member] {
            updateColorButtonStyle(button, m_globalSettings.*member);
        });
    };
    auto bindMeshColorButton = [this, setMeshField](
                                   QPushButton *button,
                                   QColor PerMeshRenderSettings::*member,
                                   const QString &dialogTitle) {
        connect(button, &QPushButton::clicked, this, [this, setMeshField, button, member, dialogTitle]() {
            const QColor picked = QColorDialog::getColor(m_meshSettings.*member, this, dialogTitle);
            if (!picked.isValid())
                return;
            if (setMeshField(member, picked))
                updateColorButtonStyle(button, picked);
        });
        m_meshSyncers.push_back([this, button, member] {
            updateColorButtonStyle(button, m_meshSettings.*member);
        });
    };

    auto bindPassButton = [this](QToolButton *button, RenderPass pass, bool showSettings) {
        connect(button, &QToolButton::clicked, this, [this, pass, showSettings]() {
            // Shift turns the click into "and make every layer look like this". The button
            // has already emitted toggled() by the time clicked() arrives, so the pass it
            // pushes out includes the on/off state this very click just set.
            const bool applyToAll =
                (QApplication::keyboardModifiers() & Qt::ShiftModifier)
                && passSupportsApplyToAll(pass);
            setCurrentRenderPass(pass);
            if (showSettings)
                setSettingsVisible(true);
            if (applyToAll)
                emit applyToAllMeshesRequested(m_meshSettings, pass);
        });
    };

    // An arrow opens its own page and closes the panel again when that page is already the
    // one showing. That is what the dropped panel button used to be for, except it now sits
    // under the pass it belongs to instead of standing apart from all of them.
    auto bindSettingsArrow = [this](QToolButton *button, RenderPass pass) {
        connect(button, &QToolButton::clicked, this, [this, pass]() {
            const bool alreadyOpen =
                m_globalSettings.settingsPanelVisible && m_globalSettings.currentPass == pass;
            setCurrentRenderPass(pass);
            setSettingsVisible(!alreadyOpen);
            syncRenderPassUiState();
        });
    };

    bindGlobalCheckBox(m_currentMeshHighlightCheck, &GlobalRenderSettings::highlightCurrentMesh);
    bindGlobalCheckBox(m_showTrackballGizmoCheck, &GlobalRenderSettings::showTrackballGizmo);
    bindGlobalCheckBox(m_showAxisGizmoCheck, &GlobalRenderSettings::showAxisGizmo);
    bindGlobalCheckBox(m_showViewCamerasCheck, &GlobalRenderSettings::showViewCameras);
    bindGlobalCheckBox(m_showRasterCamerasCheck, &GlobalRenderSettings::showRasterCameras);
    bindGlobalToolToggle(m_clipPlaneButton, &GlobalRenderSettings::clipPlaneEnabled);
    bindGlobalCheckBox(m_clipPlaneFlippedCheck, &GlobalRenderSettings::clipPlaneFlipped);
    bindGlobalCheckBox(m_clipPlaneShowPlaneCheck, &GlobalRenderSettings::clipPlaneShowPlane);
    bindGlobalEnumCombo(m_clipPlaneAxisCombo, &GlobalRenderSettings::clipPlaneAxis);
    bindGlobalEnumCombo(m_clipPlaneReferenceCombo, &GlobalRenderSettings::clipPlaneRelativeTo);
    bindGlobalFloatSpin(m_clipPlaneOffsetSpin, &GlobalRenderSettings::clipPlaneOffset);
    bindGlobalFloatSpin(m_clipPlaneRimWidthSpin, &GlobalRenderSettings::clipPlaneRimWidth);
    bindGlobalColorButton(
        m_clipPlaneRimColorButton,
        &GlobalRenderSettings::clipPlaneRimColor,
        tr("Clipping Plane Cut Color"));
    bindGlobalCheckBox(m_clipPlaneSolidCutCheck, &GlobalRenderSettings::clipPlaneSolidCut);
    bindGlobalColorButton(
        m_clipPlaneSolidCutColorButton,
        &GlobalRenderSettings::clipPlaneSolidCutColor,
        tr("Solid Cut Color"),
        QColorDialog::ShowAlphaChannel);
    connect(m_clipPlaneFreezeButton, &QPushButton::clicked, this, [this]() {
        emit clipPlaneFreezeToViewRequested();
    });
    connect(m_clipPlaneApplyButton, &QPushButton::clicked, this, [this]() {
        emit clipPlaneApplyToCurrentLayerRequested();
    });
    bindGlobalColorButton(
        m_currentMeshOutlineColorButton,
        &GlobalRenderSettings::currentMeshOutlineColor,
        tr("Current Mesh Outline Color"));
    bindGlobalColorButton(
        m_sceneBackgroundTopColorButton,
        &GlobalRenderSettings::sceneBackgroundTopColor,
        tr("Scene Background Top Color"));
    bindGlobalColorButton(
        m_sceneBackgroundBottomColorButton,
        &GlobalRenderSettings::sceneBackgroundBottomColor,
        tr("Scene Background Bottom Color"));
    bindGlobalEnumCombo(m_sceneBackgroundCombo, &GlobalRenderSettings::sceneBackground);
    // After the binding, so that the rows follow the value it has just stored
    connect(m_sceneBackgroundCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this] { syncSceneBackgroundRows(); });
    bindGlobalFloatSpin(m_environmentExposureSpin, &GlobalRenderSettings::environmentExposure);
    bindGlobalFloatSpin(m_environmentIntensitySpin, &GlobalRenderSettings::environmentIntensity);
    bindGlobalFloatSpin(m_headlightIntensitySpin, &GlobalRenderSettings::headlightIntensity);
    m_globalSyncers.push_back([this] {
        refillEnvironmentCombo();
        syncSceneBackgroundRows();
    });
    bindGlobalFloatSpin(m_currentMeshOutlineWidthSpin, &GlobalRenderSettings::currentMeshOutlineWidth);
    bindGlobalFloatSpin(m_currentMeshDilateRadiusSpin, &GlobalRenderSettings::currentMeshDilateRadius);
    bindGlobalFloatSpin(m_currentMeshErodeRadiusSpin, &GlobalRenderSettings::currentMeshErodeRadius);
    bindGlobalEnumCombo(m_currentMeshDebugViewCombo, &GlobalRenderSettings::currentMeshDebugView);
    bindGlobalCheckBox(m_gridCaptionsCheck, &GlobalRenderSettings::showGridCaptions);
    bindGlobalEnumCombo(m_gridTileShapeCombo, &GlobalRenderSettings::gridTileShape);
    bindGlobalEnumCombo(m_referenceGridCombo, &GlobalRenderSettings::referenceGrid);
    bindGlobalEnumCombo(m_gridLastRowCombo, &GlobalRenderSettings::gridLastRowAlignment);

    bindMeshCheckBox(m_decoratorVertexNormalsCheck, &PerMeshRenderSettings::decoratorVertexNormals, true);
    bindMeshCheckBox(m_decoratorFaceNormalsCheck, &PerMeshRenderSettings::decoratorFaceNormals, true);
    bindMeshCheckBox(m_decoratorCurvatureDirCheck, &PerMeshRenderSettings::decoratorCurvatureDir, true);
    bindMeshCheckBox(m_decoratorBoundaryEdgesCheck, &PerMeshRenderSettings::decoratorBoundaryEdges, true);
    bindMeshCheckBox(m_decoratorTextureSeamsCheck, &PerMeshRenderSettings::decoratorTextureSeams, true);
    bindGlobalCheckBox(m_decoratorInfoCheck, &GlobalRenderSettings::showDecoratorInfo);
    bindMeshColorButton(
        m_decoratorVertexNormalColorButton,
        &PerMeshRenderSettings::decoratorVertexNormalColor,
        tr("Decorator Vertex Normal Color"));
    bindMeshColorButton(
        m_decoratorFaceNormalColorButton,
        &PerMeshRenderSettings::decoratorFaceNormalColor,
        tr("Decorator Face Normal Color"));
    bindMeshColorButton(
        m_decoratorCurvatureDirPD1ColorButton,
        &PerMeshRenderSettings::decoratorCurvatureDirPD1Color,
        tr("Curvature Max Direction Color"));
    bindMeshColorButton(
        m_decoratorCurvatureDirPD2ColorButton,
        &PerMeshRenderSettings::decoratorCurvatureDirPD2Color,
        tr("Curvature Min Direction Color"));
    bindMeshColorButton(
        m_decoratorBoundaryEdgeColorButton,
        &PerMeshRenderSettings::decoratorBoundaryEdgeColor,
        tr("Decorator Boundary Edge Color"));
    bindMeshColorButton(
        m_decoratorTextureSeamColorButton,
        &PerMeshRenderSettings::decoratorTextureSeamColor,
        tr("Decorator Texture Seam Color"));
    bindMeshCheckBox(
        m_decoratorNonManifoldEdgesCheck, &PerMeshRenderSettings::decoratorNonManifoldEdges, true);
    bindMeshColorButton(
        m_decoratorNonManifoldEdgeColorButton,
        &PerMeshRenderSettings::decoratorNonManifoldEdgeColor,
        tr("Non-Manifold Edge Color"));
    bindMeshCheckBox(
        m_decoratorNonManifoldVerticesCheck,
        &PerMeshRenderSettings::decoratorNonManifoldVertices,
        true);
    bindMeshColorButton(
        m_decoratorNonManifoldVertexColorButton,
        &PerMeshRenderSettings::decoratorNonManifoldVertexColor,
        tr("Non-Manifold Vertex Color"));
    bindMeshFloatSpin(m_decoratorBoundaryWidthSpin, &PerMeshRenderSettings::decoratorBoundaryWidth);

    bindMeshColorButton(m_bboxColorButton, &PerMeshRenderSettings::bboxWireColor, tr("Bounding Box Wire Color"));
    bindGlobalCheckBox(m_bboxShowCornersCheck, &GlobalRenderSettings::showBoundingBoxCorners);
    bindGlobalCheckBox(m_bboxShowDimensionsCheck, &GlobalRenderSettings::showBoundingBoxDimensions);

    bindMeshEnumCombo(m_bboxStyleCombo, &PerMeshRenderSettings::boundingBoxStyle);
    bindMeshEnumCombo(m_pointColorSourceCombo, &PerMeshRenderSettings::pointColorSource);
    bindMeshColorButton(m_pointsColorButton, &PerMeshRenderSettings::pointColor, tr("Point Color"));
    bindMeshFloatSpin(m_pointSizeSpin, &PerMeshRenderSettings::pointSize);
    bindMeshCheckBox(m_pointObjectSpaceCheck, &PerMeshRenderSettings::pointSizeObjectSpace, true);
    bindMeshFloatSpin(m_pointObjectSizeSpin, &PerMeshRenderSettings::pointObjectSize);
    // Only the size that is in use can be edited.
    m_meshSyncers.push_back([this] {
        m_pointSizeSpin->setEnabled(!m_meshSettings.pointSizeObjectSpace);
        m_pointObjectSizeSpin->setEnabled(m_meshSettings.pointSizeObjectSpace);
    });
    bindMeshCheckBox(m_pointLightingCheck, &PerMeshRenderSettings::pointLighting);

    bindMeshEnumCombo(m_edgeColorSourceCombo, &PerMeshRenderSettings::edgeColorSource);
    bindMeshColorButton(m_edgeColorButton, &PerMeshRenderSettings::edgeColor, tr("Edge Color"));
    bindMeshFloatSpin(m_edgeSizeSpin, &PerMeshRenderSettings::edgeSize);
    connect(
        m_edgeColorSourceCombo,
        qOverload<int>(&QComboBox::currentIndexChanged),
        this,
        [this](int) { syncEdgeColorUiState(); });

    bindMeshColorButton(m_wireColorButton, &PerMeshRenderSettings::wireColor, tr("Wire Color"));
    bindMeshFloatSpin(m_wireSizeSpin, &PerMeshRenderSettings::wireSize);
    bindMeshCheckBox(m_wireBackfaceCullingCheck, &PerMeshRenderSettings::wireBackfaceCulling);
    bindMeshCheckBox(m_wireLightingCheck, &PerMeshRenderSettings::wireLighting);
    bindMeshCheckBox(m_wireRespectFauxCheck, &PerMeshRenderSettings::wireRespectFaux);

    bindMeshEnumCombo(m_fillMaterialCombo, &PerMeshRenderSettings::fillMaterial);

    // PBR source combos: use reference-returning lambdas so each combo writes
    // directly into the PbrFillParams sub-struct fields.
    auto bindPbrSourceCombo =
        [this](QComboBox *combo,
               std::function<FillPbrTextureSource &(PerMeshRenderSettings &)> getSource,
               std::function<int &(PerMeshRenderSettings &)> getIndex) {
            connect(
                combo,
                qOverload<int>(&QComboBox::currentIndexChanged),
                this,
                [this, combo, getSource, getIndex](int idx) {
                    if (!combo || idx < 0 || idx >= combo->count())
                        return;
                    const QVariant sourceData = combo->itemData(idx, kPbrSourceRole);
                    const QVariant textureData = combo->itemData(idx, kPbrTextureIndexRole);
                    if (!sourceData.isValid())
                        return;
                    bool changed = false;
                    const FillPbrTextureSource source =
                        static_cast<FillPbrTextureSource>(sourceData.toInt());
                    const int textureIndex = textureData.isValid() ? textureData.toInt() : -1;
                    if (getSource(m_meshSettings) != source) {
                        getSource(m_meshSettings) = source;
                        changed = true;
                    }
                    if (getIndex(m_meshSettings) != textureIndex) {
                        getIndex(m_meshSettings) = textureIndex;
                        changed = true;
                    }
                    if (!changed)
                        return;
                    syncFillPbrUiState();
                    emit meshSettingsChanged(m_meshSettings);
                });
        };
    bindPbrSourceCombo(
        m_fillPbrAlbedoCombo,
        [](PerMeshRenderSettings &s) -> FillPbrTextureSource & { return s.fillPbr.albedoSource; },
        [](PerMeshRenderSettings &s) -> int & { return s.fillPbr.albedoIndex; });
    bindPbrSourceCombo(
        m_fillPbrNormalCombo,
        [](PerMeshRenderSettings &s) -> FillPbrTextureSource & { return s.fillPbr.normalSource; },
        [](PerMeshRenderSettings &s) -> int & { return s.fillPbr.normalIndex; });
    bindPbrSourceCombo(
        m_fillPbrOcclusionCombo,
        [](PerMeshRenderSettings &s) -> FillPbrTextureSource & { return s.fillPbr.occlusionSource; },
        [](PerMeshRenderSettings &s) -> int & { return s.fillPbr.occlusionIndex; });
    bindPbrSourceCombo(
        m_fillPbrRoughnessCombo,
        [](PerMeshRenderSettings &s) -> FillPbrTextureSource & { return s.fillPbr.roughnessSource; },
        [](PerMeshRenderSettings &s) -> int & { return s.fillPbr.roughnessIndex; });
    connect(m_fillColorSourceCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_fillColorSourceCombo || idx < 0 || idx >= m_fillColorSourceCombo->count()) return;
        const QVariant data = m_fillColorSourceCombo->itemData(idx);
        if (!data.isValid()) return;
        const auto value = static_cast<FillColorSource>(data.toInt());
        if (m_meshSettings.fillPlain.colorSource == value) return;
        m_meshSettings.fillPlain.colorSource = value;
        syncFillPbrUiState();
        emit meshSettingsChanged(m_meshSettings);
    });
    connect(m_uvFillColorSourceCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_uvFillColorSourceCombo || idx < 0 || idx >= m_uvFillColorSourceCombo->count()) return;
        const QVariant data = m_uvFillColorSourceCombo->itemData(idx);
        if (!data.isValid()) return;
        const auto value = static_cast<FillColorSource>(data.toInt());
        if (m_meshSettings.fillPlain.colorSource == value) return;
        m_meshSettings.fillPlain.colorSource = value;
        emit meshSettingsChanged(m_meshSettings);
    });
    bindMeshColorButton(m_fillColorButton, &PerMeshRenderSettings::fillColor, tr("Fill Color"));
    bindMeshColorButton(m_fillPbrColorButton, &PerMeshRenderSettings::fillColor, tr("Fill Color"));
    bindMeshColorButton(m_uvFillColorButton, &PerMeshRenderSettings::fillColor, tr("Fill Color"));
    connect(m_fillShadingCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_fillShadingCombo || idx < 0 || idx >= m_fillShadingCombo->count()) return;
        const QVariant data = m_fillShadingCombo->itemData(idx);
        if (!data.isValid()) return;
        const auto value = static_cast<FillShading>(data.toInt());
        if (m_meshSettings.fillPlain.shading == value) return;
        m_meshSettings.fillPlain.shading = value;
        emit meshSettingsChanged(m_meshSettings);
    });
    bindMeshCheckBox(m_fillBackfaceCullingCheck, &PerMeshRenderSettings::fillBackfaceCulling);
    bindMeshEnumCombo(m_fillBackLightingCombo, &PerMeshRenderSettings::fillBackLighting);
    bindMeshCheckBox(m_fillLightingCheck, &PerMeshRenderSettings::fillLighting);
    bindMeshCheckBox(m_fillTextureNearestCheck, &PerMeshRenderSettings::fillTextureNearestSampling);
    bindMeshFloatSpin(m_fillOpacitySpin, &PerMeshRenderSettings::fillOpacity);
    bindMeshEnumCombo(m_fillTransparencyCombo, &PerMeshRenderSettings::fillTransparency);
    connect(m_fillPlainTextureCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_fillPlainTextureCombo) return;
        const int texIndex = m_fillPlainTextureCombo->itemData(idx).toInt();
        if (m_meshSettings.fillPlain.textureIndex == texIndex) return;
        m_meshSettings.fillPlain.textureIndex = texIndex;
        emit meshSettingsChanged(m_meshSettings);
    });
    // Sub-struct fields: use direct connects instead of member-pointer helpers.
    connect(m_fillPbrShadingCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_fillPbrShadingCombo) return;
        const auto value = static_cast<FillShading>(m_fillPbrShadingCombo->itemData(idx).toInt());
        if (m_meshSettings.fillPbr.shading == value) return;
        m_meshSettings.fillPbr.shading = value;
        emit meshSettingsChanged(m_meshSettings);
    });
    connect(m_fillNormalScaleSpin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        const float fv = static_cast<float>(v);
        if (m_meshSettings.fillPbr.normalScale == fv) return;
        m_meshSettings.fillPbr.normalScale = fv;
        emit meshSettingsChanged(m_meshSettings);
    });
    connect(m_fillNormalSpaceCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_fillNormalSpaceCombo || idx < 0 || idx >= m_fillNormalSpaceCombo->count()) return;
        const QVariant data = m_fillNormalSpaceCombo->itemData(idx);
        if (!data.isValid()) return;
        const auto value = static_cast<FillPbrNormalMapSpace>(data.toInt());
        if (m_meshSettings.fillPbr.normalMapSpace == value) return;
        m_meshSettings.fillPbr.normalMapSpace = value;
        emit meshSettingsChanged(m_meshSettings);
    });
    for (const RadianceScalingRows &rs : { m_fillRs, m_pointRs }) {
        connect(rs.enable, &QCheckBox::toggled, this, [this](bool checked) {
            if (m_meshSettings.fillPlain.radianceScaling == checked) return;
            m_meshSettings.fillPlain.radianceScaling = checked;
            syncRadianceScalingRows();
            emit meshSettingsChanged(m_meshSettings);
        });
        connect(rs.enhancement, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            const float fv = static_cast<float>(v);
            if (m_meshSettings.fillPlain.rsEnhancement == fv) return;
            m_meshSettings.fillPlain.rsEnhancement = fv;
            syncRadianceScalingRows();
            emit meshSettingsChanged(m_meshSettings);
        });
        connect(rs.resolutionBias, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            const float fv = static_cast<float>(v);
            if (m_meshSettings.fillPlain.rsResolutionBias == fv) return;
            m_meshSettings.fillPlain.rsResolutionBias = fv;
            syncRadianceScalingRows();
            emit meshSettingsChanged(m_meshSettings);
        });
    }
    connect(m_fillOcclusionStrengthSpin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        const float fv = static_cast<float>(v);
        if (m_meshSettings.fillPbr.occlusionStrength == fv) return;
        m_meshSettings.fillPbr.occlusionStrength = fv;
        emit meshSettingsChanged(m_meshSettings);
    });
    connect(m_fillRoughnessFactorSpin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        const float fv = static_cast<float>(v);
        if (m_meshSettings.fillPbr.roughnessFactor == fv) return;
        m_meshSettings.fillPbr.roughnessFactor = fv;
        emit meshSettingsChanged(m_meshSettings);
    });
    connect(m_fillMetallicFactorSpin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        const float fv = static_cast<float>(v);
        if (m_meshSettings.fillPbr.metallicFactor == fv) return;
        m_meshSettings.fillPbr.metallicFactor = fv;
        emit meshSettingsChanged(m_meshSettings);
    });
    connect(m_fillPbrMetallicCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const auto source = static_cast<FillPbrTextureSource>(m_fillPbrMetallicCombo->itemData(idx).toInt());
        if (m_meshSettings.fillPbr.metallicSource == source) return;
        m_meshSettings.fillPbr.metallicSource = source;
        syncFillPbrUiState();
        emit meshSettingsChanged(m_meshSettings);
    });
    connect(
        m_fillMaterialCombo,
        qOverload<int>(&QComboBox::currentIndexChanged),
        this,
        [this](int) { syncFillPbrUiState(); });
    connect(
        m_fillPbrAlbedoCombo,
        qOverload<int>(&QComboBox::currentIndexChanged),
        this,
        [this](int) { syncFillPbrUiState(); });
    connect(
        m_fillPbrNormalCombo,
        qOverload<int>(&QComboBox::currentIndexChanged),
        this,
        [this](int) { syncFillPbrUiState(); });
    connect(
        m_fillPbrOcclusionCombo,
        qOverload<int>(&QComboBox::currentIndexChanged),
        this,
        [this](int) { syncFillPbrUiState(); });
    connect(
        m_fillPbrRoughnessCombo,
        qOverload<int>(&QComboBox::currentIndexChanged),
        this,
        [this](int) { syncFillPbrUiState(); });
    connect(
        m_fillColorSourceCombo,
        qOverload<int>(&QComboBox::currentIndexChanged),
        this,
        [this](int) { syncFillPbrUiState(); });
    bindMeshCheckBox(m_selectionShowVerticesCheck, &PerMeshRenderSettings::showSelectionVertices);
    bindMeshFloatSpin(m_selectionPointSizeSpin, &PerMeshRenderSettings::selectionPointSize);
    bindMeshCheckBox(m_selectionShowFacesCheck, &PerMeshRenderSettings::showSelectionFaces);
    bindMeshCheckBox(m_selectionShowEdgesCheck, &PerMeshRenderSettings::showSelectionEdges);
    bindGlobalCheckBox(m_uvShowReferenceFrameCheck, &GlobalRenderSettings::uvShowReferenceFrame);
    bindGlobalCheckBox(m_uvShowFullTextureCheck, &GlobalRenderSettings::uvShowFullTexture);
    bindGlobalCheckBox(m_uvTextureNearestCheck, &GlobalRenderSettings::uvTextureNearestSampling);
    connect(
        m_uvTextureChannelCombo,
        qOverload<int>(&QComboBox::currentIndexChanged),
        this,
        [this](int channel) {
            if (m_globalSettings.uvTextureChannel == channel)
                return;
            m_globalSettings.uvTextureChannel = channel;
            emit globalSettingsChanged(m_globalSettings);
        });
    bindGlobalEnumCombo(m_qualityHistogramSourceCombo, &GlobalRenderSettings::qualityHistogramSource);
    connect(
        m_qualityHistogramColorMapCombo,
        qOverload<int>(&QComboBox::currentIndexChanged),
        this,
        [this](int idx) {
            const QString colorMapId =
                m_qualityHistogramColorMapCombo->itemData(idx).toString().trimmed().toLower();
            if (colorMapId.isEmpty())
                return;
            if (m_globalSettings.qualityHistogramColorMapId == colorMapId)
                return;
            m_globalSettings.qualityHistogramColorMapId = colorMapId;
            emit globalSettingsChanged(m_globalSettings);
        });
    connect(
        m_qualityHistogramInvertCheck,
        &QCheckBox::toggled,
        this,
        [this](bool checked) {
            if (m_globalSettings.qualityHistogramInvertColorMap == checked)
                return;
            m_globalSettings.qualityHistogramInvertColorMap = checked;
            emit globalSettingsChanged(m_globalSettings);
        });
    connect(
        m_qualityIsolinesCheck,
        &QCheckBox::toggled,
        this,
        [this](bool checked) {
            if (m_globalSettings.qualityIsolinesEnabled == checked)
                return;
            m_globalSettings.qualityIsolinesEnabled = checked;
            if (m_qualityIsolineCountSpin)
                m_qualityIsolineCountSpin->setEnabled(checked);
            emit globalSettingsChanged(m_globalSettings);
        });
    connect(
        m_qualityIsolineCountSpin,
        &QDoubleSpinBox::valueChanged,
        this,
        [this](double value) {
            const int count = std::clamp(int(std::lround(value)), 1, 100);
            if (m_globalSettings.qualityIsolineCount == count)
                return;
            m_globalSettings.qualityIsolineCount = count;
            emit globalSettingsChanged(m_globalSettings);
        });
    connect(
        m_qualityHistogramFixedRangeCheck,
        &QCheckBox::toggled,
        this,
        [this](bool checked) {
            if (m_globalSettings.qualityHistogramFixedRange == checked)
                return;
            m_globalSettings.qualityHistogramFixedRange = checked;
            syncQualityHistogramUiState();
            emit globalSettingsChanged(m_globalSettings);
        });
    connect(
        m_qualityHistogramCenterOnZeroCheck,
        &QCheckBox::toggled,
        this,
        [this](bool checked) {
            if (m_globalSettings.qualityHistogramCenterOnZero == checked)
                return;
            m_globalSettings.qualityHistogramCenterOnZero = checked;
            emit globalSettingsChanged(m_globalSettings);
        });
    connect(
        m_qualityHistogramPercentileCropSpin,
        &QDoubleSpinBox::valueChanged,
        this,
        [this](double value) {
            const float crop = std::clamp(static_cast<float>(value), 0.0f, 0.5f);
            if (m_globalSettings.qualityHistogramPercentileCrop == crop)
                return;
            m_globalSettings.qualityHistogramPercentileCrop = crop;
            emit globalSettingsChanged(m_globalSettings);
        });
    connect(
        m_qualityHistogramMinSpin,
        &QDoubleSpinBox::valueChanged,
        this,
        [this](double value) {
            const float v = static_cast<float>(value);
            if (m_globalSettings.qualityHistogramMin == v)
                return;
            m_globalSettings.qualityHistogramMin = v;
            emit globalSettingsChanged(m_globalSettings);
        });
    connect(
        m_qualityHistogramMaxSpin,
        &QDoubleSpinBox::valueChanged,
        this,
        [this](double value) {
            const float v = static_cast<float>(value);
            if (m_globalSettings.qualityHistogramMax == v)
                return;
            m_globalSettings.qualityHistogramMax = v;
            emit globalSettingsChanged(m_globalSettings);
        });
    connect(
        m_qualityBakeVertexColorButton,
        &QPushButton::clicked,
        this,
        [this]() {
            emit bakeQualityMappingToVertexColorRequested();
        });
    connect(
        m_qualityHistogramBinsSpin,
        &QDoubleSpinBox::valueChanged,
        this,
        [this](double value) {
            const int bins = std::clamp(int(std::lround(value)), 4, 512);
            if (m_globalSettings.qualityHistogramBins == bins)
                return;
            m_globalSettings.qualityHistogramBins = bins;
            emit globalSettingsChanged(m_globalSettings);
        });

    bindPassButton(m_currentMeshButton, RenderPass::CurrentMesh, true);
    bindPassButton(m_normalsDecoratorsButton, RenderPass::DecoratorNormals, false);
    bindPassButton(m_boundaryDecoratorsButton, RenderPass::DecoratorBoundary, false);
    bindPassButton(m_bboxButton, RenderPass::BoundingBox, false);
    bindPassButton(m_pointsButton, RenderPass::Points, false);
    bindPassButton(m_edgesButton, RenderPass::Edges, false);
    bindPassButton(m_wireButton, RenderPass::Wireframe, false);
    bindPassButton(m_fillButton, RenderPass::Fill, false);
    bindPassButton(m_selectionButton, RenderPass::Selection, false);
    bindPassButton(m_qualityHistogramButton, RenderPass::QualityHistogram, false);
    // Clicking it toggles the cut and selects the pass; the arrow below opens its page.
    // Unlike the mesh passes there is nothing per-layer to apply to all.
    bindPassButton(m_clipPlaneButton, RenderPass::ClipPlane, false);

    bindSettingsArrow(m_currentMeshSettingsArrow, RenderPass::CurrentMesh);
    bindSettingsArrow(m_normalsDecoratorsSettingsArrow, RenderPass::DecoratorNormals);
    bindSettingsArrow(m_boundaryDecoratorsSettingsArrow, RenderPass::DecoratorBoundary);
    bindSettingsArrow(m_bboxSettingsArrow, RenderPass::BoundingBox);
    bindSettingsArrow(m_pointsSettingsArrow, RenderPass::Points);
    bindSettingsArrow(m_edgesSettingsArrow, RenderPass::Edges);
    bindSettingsArrow(m_wireSettingsArrow, RenderPass::Wireframe);
    bindSettingsArrow(m_fillSettingsArrow, RenderPass::Fill);
    bindSettingsArrow(m_selectionSettingsArrow, RenderPass::Selection);
    bindSettingsArrow(m_qualityHistogramSettingsArrow, RenderPass::QualityHistogram);
    bindSettingsArrow(m_clipPlaneSettingsArrow, RenderPass::ClipPlane);

    bindMeshToolToggle(m_bboxButton, &PerMeshRenderSettings::showBoundingBox);
    // Plain pass toggles, like Points/Edges/Wire/Fill: each owns only its master flag and
    // leaves the checkboxes alone, so switching a pass off and on is lossless.
    bindMeshToolToggle(m_normalsDecoratorsButton, &PerMeshRenderSettings::decoratorNormals);
    bindMeshToolToggle(m_boundaryDecoratorsButton, &PerMeshRenderSettings::decoratorBoundary);
    bindMeshToolToggle(m_pointsButton, &PerMeshRenderSettings::showPoints);
    bindMeshToolToggle(m_edgesButton, &PerMeshRenderSettings::showEdges);
    bindMeshToolToggle(m_wireButton, &PerMeshRenderSettings::showWire);
    bindMeshToolToggle(m_fillButton, &PerMeshRenderSettings::showFill);
    bindMeshToolToggle(m_selectionButton, &PerMeshRenderSettings::showSelection);
    bindGlobalToolToggle(m_qualityHistogramButton, &GlobalRenderSettings::showQualityHistogram);

    updateColorButtonStyle(m_currentMeshOutlineColorButton, m_globalSettings.currentMeshOutlineColor);
    updateColorButtonStyle(m_sceneBackgroundTopColorButton, m_globalSettings.sceneBackgroundTopColor);
    updateColorButtonStyle(
        m_sceneBackgroundBottomColorButton,
        m_globalSettings.sceneBackgroundBottomColor);
    updateColorButtonStyle(m_decoratorVertexNormalColorButton, m_meshSettings.decoratorVertexNormalColor);
    updateColorButtonStyle(m_decoratorFaceNormalColorButton, m_meshSettings.decoratorFaceNormalColor);
    updateColorButtonStyle(m_decoratorCurvatureDirPD1ColorButton, m_meshSettings.decoratorCurvatureDirPD1Color);
    updateColorButtonStyle(m_decoratorCurvatureDirPD2ColorButton, m_meshSettings.decoratorCurvatureDirPD2Color);
    updateColorButtonStyle(m_decoratorBoundaryEdgeColorButton, m_meshSettings.decoratorBoundaryEdgeColor);
    updateColorButtonStyle(m_decoratorTextureSeamColorButton, m_meshSettings.decoratorTextureSeamColor);
    updateColorButtonStyle(
        m_decoratorNonManifoldEdgeColorButton, m_meshSettings.decoratorNonManifoldEdgeColor);
    updateColorButtonStyle(
        m_decoratorNonManifoldVertexColorButton, m_meshSettings.decoratorNonManifoldVertexColor);
    updateColorButtonStyle(m_bboxColorButton, m_meshSettings.bboxWireColor);
    updateColorButtonStyle(m_pointsColorButton, m_meshSettings.pointColor);
    updateColorButtonStyle(m_edgeColorButton, m_meshSettings.edgeColor);
    updateColorButtonStyle(m_wireColorButton, m_meshSettings.wireColor);
    updateColorButtonStyle(m_fillColorButton, m_meshSettings.fillColor);
    updateColorButtonStyle(m_fillPbrColorButton, m_meshSettings.fillColor);
    setPointColorSourceAvailability(false, false);
    setEdgeColorSourceAvailability(false, false, false, false);
    setPointLightingAvailability(false);
    setFillColorSourceAvailability(false, false, false, false, false);
    setFillPbrMapAvailability(false, false, false);
    if (m_settingsStack)
        m_settingsStack->setCurrentIndex(renderPassPageIndex(m_globalSettings.currentPass));
    syncViewerSettingsModeUi();
    if (m_settingsContainer)
        m_settingsContainer->setVisible(m_globalSettings.settingsPanelVisible);
    updateSettingsPanelGeometry();
    syncRenderPassUiState();
}

int RenderOverlayPanel::renderPassPageIndex(RenderPass pass) const
{
    if (m_viewerModeUv && pass == RenderPass::Fill)
        return 10;
    switch (pass) {
    case RenderPass::CurrentMesh: return 0;
    case RenderPass::DecoratorNormals: return 1;
    case RenderPass::DecoratorBoundary: return 2;
    case RenderPass::BoundingBox: return 3;
    case RenderPass::Points: return 4;
    case RenderPass::Edges: return 5;
    case RenderPass::Wireframe: return 6;
    case RenderPass::Fill: return 7;
    case RenderPass::Selection: return 8;
    case RenderPass::QualityHistogram: return 9;
    case RenderPass::ClipPlane: return 11;   // 10 is the UV fill page
    }
    return 0;
}

// The panel's controls take the application palette, so its surface must follow it too: a
// fixed light surface under the white text of a dark palette left every label unreadable.
// Window and WindowText at the alphas the light design used give the same look there.
void RenderOverlayPanel::applySettingsContainerStyle()
{
    const QColor surface = palette().color(QPalette::Window);
    const QColor ink = palette().color(QPalette::WindowText);
    const auto rgba = [](const QColor &c, int alpha) {
        return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(alpha);
    };
    m_settingsContainer->setStyleSheet(QStringLiteral(
        "#settingsContainer { background: %1; border: 1px solid %2; border-radius: 4px; }"
        "#settingsContainer QLabel { border: none; background: transparent; }"
        "#settingsContainer, #settingsContainer QLabel, #settingsContainer QCheckBox, #settingsContainer QComboBox, #settingsContainer QDoubleSpinBox { font-size: 11px; }"
        "#settingsContainer QLabel#settingsTitle { font-size: 10px; font-weight: bold; color: %3; }"
        "#settingsContainer QPushButton[panelAction=\"true\"] { font-size: 10px; padding: 1px 6px; background: %4; color: %5; border: 1px solid %2; border-radius: 3px; }"
        "#settingsContainer QPushButton[panelAction=\"true\"]:pressed { background: rgba(36,132,210,195); color: white; }")
        .arg(rgba(surface, 185), rgba(ink, 100), rgba(ink, 200), rgba(surface, 220), rgba(ink, 255)));
}

void RenderOverlayPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && m_settingsContainer)
        applySettingsContainerStyle();
}

void RenderOverlayPanel::setCurrentRenderPass(RenderPass pass)
{
    if (m_globalSettings.currentPass == pass)
        return;
    m_globalSettings.currentPass = pass;
    if (m_settingsStack)
        m_settingsStack->setCurrentIndex(renderPassPageIndex(pass));
    updateSettingsPanelGeometry();
    syncRenderPassUiState();
    emit globalSettingsChanged(m_globalSettings);
}

void RenderOverlayPanel::setSettingsVisible(bool visible)
{
    if (m_globalSettings.settingsPanelVisible == visible)
        return;
    m_globalSettings.settingsPanelVisible = visible;
    if (m_settingsContainer)
        m_settingsContainer->setVisible(visible);
    updateSettingsPanelGeometry();
    adjustSize();
    syncRenderPassUiState();
    emit globalSettingsChanged(m_globalSettings);
}

void RenderOverlayPanel::updateSettingsPanelGeometry()
{
    if (m_fillMaterialStack)
        m_fillMaterialStack->updateGeometry();
    if (m_viewerSettingsStack)
        m_viewerSettingsStack->updateGeometry();
    if (m_settingsStack)
        m_settingsStack->updateGeometry();
    if (m_settingsContainer)
        m_settingsContainer->updateGeometry();
    updateGeometry();
    adjustSize();
}

void RenderOverlayPanel::setViewerModeUv(bool uvMode)
{
    if (m_viewerModeUv == uvMode)
        return;
    m_viewerModeUv = uvMode;
    syncViewerSettingsModeUi();
    // If currently showing the fill pass, switch between the 3D and UV fill pages.
    if (m_globalSettings.currentPass == RenderPass::Fill && m_settingsStack) {
        m_settingsStack->setCurrentIndex(renderPassPageIndex(RenderPass::Fill));
        updateSettingsPanelGeometry();
    }
}

void RenderOverlayPanel::syncViewerSettingsModeUi()
{
    if (!m_viewerSettingsStack)
        return;
    m_viewerSettingsStack->setCurrentIndex(0);
}

void RenderOverlayPanel::setGlobalSettings(const RenderSettings &settings)
{
    m_globalSettings = settings;

    // Reverse half of every bindGlobal* call; see m_globalSyncers.
    for (const auto &sync : m_globalSyncers)
        sync();

    if (m_showTrackballGizmoCheck) {
        QSignalBlocker blocker(m_showTrackballGizmoCheck);
        m_showTrackballGizmoCheck->setChecked(m_globalSettings.showTrackballGizmo);
    }
    if (m_showAxisGizmoCheck) {
        QSignalBlocker blocker(m_showAxisGizmoCheck);
        m_showAxisGizmoCheck->setChecked(m_globalSettings.showAxisGizmo);
    }
    if (m_uvShowFullTextureCheck) {
        QSignalBlocker blocker(m_uvShowFullTextureCheck);
        m_uvShowFullTextureCheck->setChecked(m_globalSettings.uvShowFullTexture);
    }
    if (m_uvTextureChannelCombo) {
        QSignalBlocker blocker(m_uvTextureChannelCombo);
        m_uvTextureChannelCombo->setCurrentIndex(
            std::clamp(m_globalSettings.uvTextureChannel, 0, 3));
    }
    if (m_bboxShowCornersCheck) {
        QSignalBlocker blocker(m_bboxShowCornersCheck);
        m_bboxShowCornersCheck->setChecked(m_globalSettings.showBoundingBoxCorners);
    }
    if (m_bboxShowDimensionsCheck) {
        QSignalBlocker blocker(m_bboxShowDimensionsCheck);
        m_bboxShowDimensionsCheck->setChecked(m_globalSettings.showBoundingBoxDimensions);
    }
    if (m_settingsContainer
        && m_settingsContainer->isVisible() != m_globalSettings.settingsPanelVisible) {
        m_settingsContainer->setVisible(m_globalSettings.settingsPanelVisible);
        updateSettingsPanelGeometry();
        adjustSize();
    }
    if (m_currentMeshDilateRadiusSpin) {
        QSignalBlocker blocker(m_currentMeshDilateRadiusSpin);
        m_currentMeshDilateRadiusSpin->setValue(m_globalSettings.currentMeshDilateRadius);
    }
    if (m_currentMeshDebugViewCombo) {
        QSignalBlocker blocker(m_currentMeshDebugViewCombo);
        const int value = static_cast<int>(m_globalSettings.currentMeshDebugView);
        for (int i = 0; i < m_currentMeshDebugViewCombo->count(); ++i) {
            if (m_currentMeshDebugViewCombo->itemData(i).toInt() == value) {
                m_currentMeshDebugViewCombo->setCurrentIndex(i);
                break;
            }
        }
    }
    if (m_qualityHistogramBinsSpin) {
        QSignalBlocker blocker(m_qualityHistogramBinsSpin);
        m_qualityHistogramBinsSpin->setValue(m_globalSettings.qualityHistogramBins);
    }
    if (m_qualityHistogramFixedRangeCheck) {
        QSignalBlocker blocker(m_qualityHistogramFixedRangeCheck);
        m_qualityHistogramFixedRangeCheck->setChecked(m_globalSettings.qualityHistogramFixedRange);
    }
    if (m_qualityHistogramCenterOnZeroCheck) {
        QSignalBlocker blocker(m_qualityHistogramCenterOnZeroCheck);
        m_qualityHistogramCenterOnZeroCheck->setChecked(m_globalSettings.qualityHistogramCenterOnZero);
    }
    if (m_qualityHistogramPercentileCropSpin) {
        QSignalBlocker blocker(m_qualityHistogramPercentileCropSpin);
        m_qualityHistogramPercentileCropSpin->setValue(m_globalSettings.qualityHistogramPercentileCrop);
    }
    if (m_qualityHistogramMinSpin) {
        QSignalBlocker blocker(m_qualityHistogramMinSpin);
        m_qualityHistogramMinSpin->setValue(m_globalSettings.qualityHistogramMin);
    }
    if (m_qualityHistogramMaxSpin) {
        QSignalBlocker blocker(m_qualityHistogramMaxSpin);
        m_qualityHistogramMaxSpin->setValue(m_globalSettings.qualityHistogramMax);
    }
    if (m_qualityHistogramColorMapCombo) {
        QSignalBlocker blocker(m_qualityHistogramColorMapCombo);
        QString value = m_globalSettings.qualityHistogramColorMapId.trimmed().toLower();
        int idx = m_qualityHistogramColorMapCombo->findData(value);
        if (idx < 0) {
            idx = m_qualityHistogramColorMapCombo->findData(
                ColorMapRegistry::instance().fallbackMapId());
        }
        if (idx < 0 && m_qualityHistogramColorMapCombo->count() > 0)
            idx = 0;
        if (idx >= 0) {
            m_qualityHistogramColorMapCombo->setCurrentIndex(idx);
            m_globalSettings.qualityHistogramColorMapId =
                m_qualityHistogramColorMapCombo->itemData(idx).toString();
        }
    }
    if (m_qualityHistogramInvertCheck) {
        QSignalBlocker blocker(m_qualityHistogramInvertCheck);
        m_qualityHistogramInvertCheck->setChecked(m_globalSettings.qualityHistogramInvertColorMap);
    }
    syncQualityHistogramUiState();
    if (m_settingsContainer)
        m_settingsContainer->setVisible(m_globalSettings.settingsPanelVisible);
    if (m_settingsStack)
        m_settingsStack->setCurrentIndex(renderPassPageIndex(m_globalSettings.currentPass));
    syncViewerSettingsModeUi();
    updateSettingsPanelGeometry();

    syncRenderPassUiState();
}

void RenderOverlayPanel::setMeshSettings(const PerMeshRenderSettings &settings)
{
    m_meshSettings = settings;

    // Reverse half of every bindMesh* call; see m_meshSyncers.
    for (const auto &sync : m_meshSyncers)
        sync();

    if (m_normalsDecoratorsButton) {
        QSignalBlocker blocker(m_normalsDecoratorsButton);
        m_normalsDecoratorsButton->setChecked(m_meshSettings.decoratorNormals);
    }
    if (m_pointsButton) {
        QSignalBlocker blocker(m_pointsButton);
        m_pointsButton->setChecked(m_meshSettings.showPoints);
    }
    if (m_wireButton) {
        QSignalBlocker blocker(m_wireButton);
        m_wireButton->setChecked(m_meshSettings.showWire);
    }
    if (m_selectionButton) {
        QSignalBlocker blocker(m_selectionButton);
        m_selectionButton->setChecked(m_meshSettings.showSelection);
    }
    if (m_selectionShowFacesCheck) {
        QSignalBlocker blocker(m_selectionShowFacesCheck);
        m_selectionShowFacesCheck->setChecked(m_meshSettings.showSelectionFaces);
    }
    if (m_decoratorFaceNormalsCheck) {
        QSignalBlocker blocker(m_decoratorFaceNormalsCheck);
        m_decoratorFaceNormalsCheck->setChecked(m_meshSettings.decoratorFaceNormals);
    }
    if (m_decoratorBoundaryEdgesCheck) {
        QSignalBlocker blocker(m_decoratorBoundaryEdgesCheck);
        m_decoratorBoundaryEdgesCheck->setChecked(m_meshSettings.decoratorBoundaryEdges);
    }
    if (m_decoratorNonManifoldEdgesCheck) {
        QSignalBlocker blocker(m_decoratorNonManifoldEdgesCheck);
        m_decoratorNonManifoldEdgesCheck->setChecked(m_meshSettings.decoratorNonManifoldEdges);
    }
    if (m_pointLightingCheck) {
        QSignalBlocker blocker(m_pointLightingCheck);
        m_pointLightingCheck->setChecked(m_meshSettings.pointLighting);
    }
    if (m_wireBackfaceCullingCheck) {
        QSignalBlocker blocker(m_wireBackfaceCullingCheck);
        m_wireBackfaceCullingCheck->setChecked(m_meshSettings.wireBackfaceCulling);
    }
    if (m_fillLightingCheck) {
        QSignalBlocker blocker(m_fillLightingCheck);
        m_fillLightingCheck->setChecked(m_meshSettings.fillLighting);
    }
    if (m_fillNormalScaleSpin) {
        QSignalBlocker blocker(m_fillNormalScaleSpin);
        m_fillNormalScaleSpin->setValue(m_meshSettings.fillPbr.normalScale);
    }
    if (m_fillNormalSpaceCombo) {
        QSignalBlocker blocker(m_fillNormalSpaceCombo);
        const int value = static_cast<int>(m_meshSettings.fillPbr.normalMapSpace);
        for (int i = 0; i < m_fillNormalSpaceCombo->count(); ++i) {
            if (m_fillNormalSpaceCombo->itemData(i).toInt() == value) {
                m_fillNormalSpaceCombo->setCurrentIndex(i);
                break;
            }
        }
    }
    syncRadianceScalingRows();
    if (m_fillOcclusionStrengthSpin) {
        QSignalBlocker blocker(m_fillOcclusionStrengthSpin);
        m_fillOcclusionStrengthSpin->setValue(m_meshSettings.fillPbr.occlusionStrength);
    }
    if (m_fillMetallicFactorSpin) {
        QSignalBlocker blocker(m_fillMetallicFactorSpin);
        m_fillMetallicFactorSpin->setValue(m_meshSettings.fillPbr.metallicFactor);
    }
    if (m_fillRoughnessFactorSpin) {
        QSignalBlocker blocker(m_fillRoughnessFactorSpin);
        m_fillRoughnessFactorSpin->setValue(m_meshSettings.fillPbr.roughnessFactor);
    }
    if (m_pointSizeSpin) {
        QSignalBlocker blocker(m_pointSizeSpin);
        m_pointSizeSpin->setValue(m_meshSettings.pointSize);
    }
    if (m_selectionPointSizeSpin) {
        QSignalBlocker blocker(m_selectionPointSizeSpin);
        m_selectionPointSizeSpin->setValue(m_meshSettings.selectionPointSize);
    }
    if (m_edgeSizeSpin) {
        QSignalBlocker blocker(m_edgeSizeSpin);
        m_edgeSizeSpin->setValue(m_meshSettings.edgeSize);
    }
    if (m_fillShadingCombo) {
        QSignalBlocker blocker(m_fillShadingCombo);
        const int value = static_cast<int>(m_meshSettings.fillPlain.shading);
        for (int i = 0; i < m_fillShadingCombo->count(); ++i) {
            if (m_fillShadingCombo->itemData(i).toInt() == value) {
                m_fillShadingCombo->setCurrentIndex(i);
                break;
            }
        }
    }
    if (m_fillPbrShadingCombo) {
        QSignalBlocker blocker(m_fillPbrShadingCombo);
        const int value = static_cast<int>(m_meshSettings.fillPbr.shading);
        for (int i = 0; i < m_fillPbrShadingCombo->count(); ++i) {
            if (m_fillPbrShadingCombo->itemData(i).toInt() == value) {
                m_fillPbrShadingCombo->setCurrentIndex(i);
                break;
            }
        }
    }
    rebuildFillPbrSourceCombos();
    if (m_fillColorSourceCombo) {
        QSignalBlocker blocker(m_fillColorSourceCombo);
        const int value = static_cast<int>(m_meshSettings.fillPlain.colorSource);
        for (int i = 0; i < m_fillColorSourceCombo->count(); ++i) {
            if (m_fillColorSourceCombo->itemData(i).toInt() == value) {
                m_fillColorSourceCombo->setCurrentIndex(i);
                break;
            }
        }
    }
    if (m_uvFillColorSourceCombo) {
        QSignalBlocker blocker(m_uvFillColorSourceCombo);
        const int value = static_cast<int>(m_meshSettings.fillPlain.colorSource);
        for (int i = 0; i < m_uvFillColorSourceCombo->count(); ++i) {
            if (m_uvFillColorSourceCombo->itemData(i).toInt() == value) {
                m_uvFillColorSourceCombo->setCurrentIndex(i);
                break;
            }
        }
    }
    if (m_fillPlainTextureCombo) {
        QSignalBlocker blocker(m_fillPlainTextureCombo);
        int selectIdx = 0;
        for (int i = 0; i < m_fillPlainTextureCombo->count(); ++i) {
            if (m_fillPlainTextureCombo->itemData(i).toInt() == m_meshSettings.fillPlain.textureIndex) {
                selectIdx = i;
                break;
            }
        }
        m_fillPlainTextureCombo->setCurrentIndex(selectIdx);
    }
    syncFillPbrUiState();
    syncEdgeColorUiState();

}

void RenderOverlayPanel::setPointColorSourceAvailability(
    bool hasVertexColors, bool hasVertexQuality)
{
    if (!m_pointColorSourceCombo)
        return;

    const int vertexIndex =
        m_pointColorSourceCombo->findData(static_cast<int>(PointColorSource::PerVertex));
    const int qualityIndex =
        m_pointColorSourceCombo->findData(static_cast<int>(PointColorSource::PerVertexQuality));
    if (vertexIndex >= 0) {
        m_pointColorSourceCombo->setItemData(
            vertexIndex,
            hasVertexColors ? QVariant() : QVariant(0),
            Qt::UserRole - 1);
    }
    if (qualityIndex >= 0) {
        m_pointColorSourceCombo->setItemData(
            qualityIndex,
            hasVertexQuality ? QVariant() : QVariant(0),
            Qt::UserRole - 1);
    }
}

void RenderOverlayPanel::setEdgeColorSourceAvailability(
    bool hasVertexColors, bool hasEdgeColors, bool hasVertexQuality, bool hasEdgeQuality)
{
    if (!m_edgeColorSourceCombo)
        return;

    const std::pair<EdgeColorSource, bool> sources[] = {
        { EdgeColorSource::PerVertex, hasVertexColors },
        { EdgeColorSource::PerEdge, hasEdgeColors },
        { EdgeColorSource::PerVertexQuality, hasVertexQuality },
        { EdgeColorSource::PerEdgeQuality, hasEdgeQuality },
    };
    for (const auto &[source, available] : sources) {
        const int index = m_edgeColorSourceCombo->findData(static_cast<int>(source));
        if (index >= 0)
            m_edgeColorSourceCombo->setItemData(
                index, available ? QVariant() : QVariant(0), Qt::UserRole - 1);
    }
}

void RenderOverlayPanel::syncEdgeColorUiState()
{
    if (m_edgeColorButton)
        m_edgeColorButton->setEnabled(
            m_meshSettings.edgeColorSource == EdgeColorSource::Constant);
}

void RenderOverlayPanel::setPointLightingAvailability(bool hasVertexNormals)
{
    if (!m_pointLightingCheck)
        return;
    m_pointLightingCheck->setEnabled(hasVertexNormals);
}

void RenderOverlayPanel::setFillColorSourceAvailability(
    bool hasVertexColors,
    bool hasFaceColors,
    bool hasVertexQuality,
    bool hasFaceQuality,
    bool hasTextures)
{
    if (!m_fillColorSourceCombo)
        return;
    m_fillHasTextures = hasTextures;

    const int vertexIndex =
        m_fillColorSourceCombo->findData(static_cast<int>(FillColorSource::PerVertex));
    const int faceIndex =
        m_fillColorSourceCombo->findData(static_cast<int>(FillColorSource::PerFace));
    const int vertexQualityIndex =
        m_fillColorSourceCombo->findData(static_cast<int>(FillColorSource::PerVertexQuality));
    const int faceQualityIndex =
        m_fillColorSourceCombo->findData(static_cast<int>(FillColorSource::PerFaceQuality));
    const int textureIndex =
        m_fillColorSourceCombo->findData(static_cast<int>(FillColorSource::Texture));

    if (vertexIndex >= 0) {
        m_fillColorSourceCombo->setItemData(
            vertexIndex,
            hasVertexColors ? QVariant() : QVariant(0),
            Qt::UserRole - 1);
    }
    if (faceIndex >= 0) {
        m_fillColorSourceCombo->setItemData(
            faceIndex,
            hasFaceColors ? QVariant() : QVariant(0),
            Qt::UserRole - 1);
    }
    if (vertexQualityIndex >= 0) {
        m_fillColorSourceCombo->setItemData(
            vertexQualityIndex,
            hasVertexQuality ? QVariant() : QVariant(0),
            Qt::UserRole - 1);
    }
    if (faceQualityIndex >= 0) {
        m_fillColorSourceCombo->setItemData(
            faceQualityIndex,
            hasFaceQuality ? QVariant() : QVariant(0),
            Qt::UserRole - 1);
    }
    if (textureIndex >= 0) {
        m_fillColorSourceCombo->setItemData(
            textureIndex,
            hasTextures ? QVariant() : QVariant(0),
            Qt::UserRole - 1);
    }
    rebuildFillPbrSourceCombos();
    if (m_uvShowFullTextureCheck)
        m_uvShowFullTextureCheck->setEnabled(hasTextures);
    syncFillPbrUiState();
}

void RenderOverlayPanel::setFillPbrMapAvailability(
    bool hasNormalMap,
    bool hasOcclusionMap,
    bool hasRoughnessMap)
{
    m_fillHasNormalMap = hasNormalMap;
    m_fillHasOcclusionMap = hasOcclusionMap;
    m_fillHasRoughnessMap = hasRoughnessMap;
    syncFillPbrUiState();
}

void RenderOverlayPanel::setFillPbrTextureNames(const QStringList &textureNames)
{
    if (m_fillTextureNames == textureNames)
        return;
    m_fillTextureNames = textureNames;
    rebuildFillPbrSourceCombos();
    // Also rebuild the plain material texture picker.
    if (m_fillPlainTextureCombo) {
        QSignalBlocker blocker(m_fillPlainTextureCombo);
        const int prevIndex = m_meshSettings.fillPlain.textureIndex;
        m_fillPlainTextureCombo->clear();
        m_fillPlainTextureCombo->addItem(tr("Automatic (per-face assignment)"), -1);
        for (int i = 0; i < m_fillTextureNames.size(); ++i)
            m_fillPlainTextureCombo->addItem(m_fillTextureNames.at(i), i);
        int selectIdx = 0;
        for (int i = 0; i < m_fillPlainTextureCombo->count(); ++i) {
            if (m_fillPlainTextureCombo->itemData(i).toInt() == prevIndex) {
                selectIdx = i;
                break;
            }
        }
        m_fillPlainTextureCombo->setCurrentIndex(selectIdx);
    }
}

void RenderOverlayPanel::rebuildFillPbrSourceCombos()
{
    using S = FillPbrTextureSource;
    const PbrFillParams &pbr = m_meshSettings.fillPbr;
    rebuildFillPbrSourceCombo(
        m_fillPbrAlbedoCombo,
        { { tr("Color"), S::Constant }, { tr("Per-Vertex"), S::PerVertex }, { tr("Per-Face"), S::PerFace } },
        pbr.albedoSource, pbr.albedoIndex);
    rebuildFillPbrSourceCombo(
        m_fillPbrRoughnessCombo, { { tr("Value"), S::Constant }, { tr("Scalar"), S::Scalar } },
        pbr.roughnessSource, pbr.roughnessIndex);
    rebuildFillPbrSourceCombo(
        m_fillPbrOcclusionCombo, { { tr("None"), S::None }, { tr("Scalar"), S::Scalar } },
        pbr.occlusionSource, pbr.occlusionIndex);
    rebuildFillPbrSourceCombo(
        m_fillPbrNormalCombo, { { tr("None"), S::None } }, pbr.normalSource, pbr.normalIndex);
    if (m_fillPbrMetallicCombo) {
        QSignalBlocker blocker(m_fillPbrMetallicCombo);
        m_fillPbrMetallicCombo->setCurrentIndex(
            m_fillPbrMetallicCombo->findData(static_cast<int>(pbr.metallicSource)));
    }
}

void RenderOverlayPanel::rebuildFillPbrSourceCombo(
    QComboBox *combo,
    const QList<QPair<QString, FillPbrTextureSource>> &fixedItems,
    FillPbrTextureSource currentSource,
    int currentTextureIndex)
{
    if (!combo)
        return;

    QSignalBlocker blocker(combo);
    combo->clear();

    auto addItem = [this, combo](const QString &label, FillPbrTextureSource source, int textureIndex) {
        combo->addItem(label);
        const int idx = combo->count() - 1;
        combo->setItemData(idx, static_cast<int>(source), kPbrSourceRole);
        combo->setItemData(idx, textureIndex, kPbrTextureIndexRole);
        if (source == FillPbrTextureSource::Texture && !m_fillHasTextures)
            combo->setItemData(idx, QVariant(0), Qt::UserRole - 1);
    };

    bool currentListed = currentSource == FillPbrTextureSource::Texture;
    for (const auto &[label, source] : fixedItems) {
        addItem(label, source, -1);
        currentListed = currentListed || source == currentSource;
    }
    // A source this input no longer offers, from a stored render state (a constant normal, a
    // white base color): listed while it is the one in use, so the combo says what is drawn.
    if (!currentListed) {
        const QString label = currentSource == FillPbrTextureSource::None ? tr("None")
            : currentSource == FillPbrTextureSource::Constant             ? tr("Constant")
            : currentSource == FillPbrTextureSource::Scalar               ? tr("Scalar")
                                                                          : tr("Other");
        addItem(label, currentSource, -1);
    }
    addItem(tr("Texture (auto)"), FillPbrTextureSource::Texture, -1);
    for (int i = 0; i < m_fillTextureNames.size(); ++i)
        addItem(m_fillTextureNames.at(i), FillPbrTextureSource::Texture, i);

    syncFillPbrSourceCombo(combo, currentSource, currentTextureIndex);
}

void RenderOverlayPanel::syncFillPbrSourceCombo(
    QComboBox *combo,
    FillPbrTextureSource currentSource,
    int currentTextureIndex)
{
    if (!combo)
        return;

    QSignalBlocker blocker(combo);
    int selected = -1;
    const int sourceValue = static_cast<int>(currentSource);
    for (int i = 0; i < combo->count(); ++i) {
        const int itemSource = combo->itemData(i, kPbrSourceRole).toInt();
        const int itemTexIndex = combo->itemData(i, kPbrTextureIndexRole).toInt();
        if (itemSource == sourceValue && itemTexIndex == currentTextureIndex) {
            selected = i;
            break;
        }
    }
    if (selected < 0) {
        for (int i = 0; i < combo->count(); ++i) {
            const int itemSource = combo->itemData(i, kPbrSourceRole).toInt();
            const int itemTexIndex = combo->itemData(i, kPbrTextureIndexRole).toInt();
            if (itemSource == sourceValue && itemTexIndex == -1) {
                selected = i;
                break;
            }
        }
    }
    if (selected < 0)
        selected = 0;
    combo->setCurrentIndex(selected);
}

// Radiance scaling (Vergne et al., 2010): the lighting is scaled by the surface's curvature in
// screen space, so convexities brighten and concavities darken, whatever the colour source. It is
// the same setting for a layer's surface and its points, so both pages carry the same rows.
RenderOverlayPanel::RadianceScalingRows RenderOverlayPanel::buildRadianceScalingRows(
    QFormLayout *form, QWidget *page)
{
    RadianceScalingRows rows;
    rows.enable = new QCheckBox(page);
    rows.enable->setChecked(m_meshSettings.fillPlain.radianceScaling);
    rows.enable->setToolTip(
        tr("Enhance the shape: the lighting is scaled by the curvature as seen on screen, so "
           "convexities brighten and concavities darken. The curvature is measured in pixels, "
           "so a smaller object comes out crisper. One setting for the layer's surface and its "
           "points (those that have normals), shared by the Fill and Points settings."));
    form->addRow(tr("Radiance scaling"), makeCenteredFieldContainer(rows.enable, page));
    rows.enhancement = new QDoubleSpinBox(page);
    rows.enhancement->setRange(0.0, 1.0);
    rows.enhancement->setSingleStep(0.05);
    rows.enhancement->setDecimals(2);
    rows.enhancement->setValue(m_meshSettings.fillPlain.rsEnhancement);
    form->addRow(tr("RS Enhancement"), rows.enhancement);
    rows.resolutionBias = new QDoubleSpinBox(page);
    rows.resolutionBias->setRange(0.0, 1.0);
    rows.resolutionBias->setSingleStep(0.1);
    rows.resolutionBias->setDecimals(2);
    rows.resolutionBias->setValue(m_meshSettings.fillPlain.rsResolutionBias);
    rows.resolutionBias->setToolTip(
        tr("The curvature is measured in screen pixels, so the same surface is enhanced less in a "
           "bigger view or a higher-resolution capture. 0 leaves that as it is; 1 compensates for "
           "it fully, so the strength is the same whatever the resolution (as in a view 1000 "
           "pixels high)."));
    form->addRow(tr("RS Resolution Bias"), rows.resolutionBias);
    return rows;
}

// Both sets of rows show the one setting. The gain and its direction mean something only with the
// option on; shown always, like the other controls, but greyed.
void RenderOverlayPanel::syncRadianceScalingRows()
{
    const auto &plain = m_meshSettings.fillPlain;
    for (const RadianceScalingRows &rs : { m_fillRs, m_pointRs }) {
        if (!rs.enable)
            continue;
        const QSignalBlocker b1(rs.enable);
        const QSignalBlocker b2(rs.enhancement);
        const QSignalBlocker b3(rs.resolutionBias);
        rs.enable->setChecked(plain.radianceScaling);
        rs.enhancement->setValue(plain.rsEnhancement);
        rs.resolutionBias->setValue(plain.rsResolutionBias);
        rs.resolutionBias->setEnabled(plain.radianceScaling);
        rs.enhancement->setEnabled(plain.radianceScaling);
    }
}

void RenderOverlayPanel::syncFillPbrUiState()
{
    const bool usePbr = (m_meshSettings.fillMaterial == FillMaterial::Pbr);
    const bool usePlain = !usePbr;
    const bool textureColorSource =
        (m_meshSettings.fillPlain.colorSource == FillColorSource::Texture);
    if (m_fillPlainForm)
        m_fillPlainForm->setRowVisible(m_fillPlainTextureCombo, usePlain && textureColorSource);

    if (m_fillMaterialStack) {
        m_fillMaterialStack->setCurrentIndex(usePbr ? 1 : 0);
    }
    updateSettingsPanelGeometry();

    const bool constantAlbedo = (m_meshSettings.fillPbr.albedoSource == FillPbrTextureSource::Constant);
    if (m_fillPbrAlbedoCombo)
        m_fillPbrAlbedoCombo->setEnabled(usePbr);
    if (m_fillPbrNormalCombo)
        m_fillPbrNormalCombo->setEnabled(usePbr);
    if (m_fillPbrOcclusionCombo)
        m_fillPbrOcclusionCombo->setEnabled(usePbr);
    if (m_fillPbrRoughnessCombo)
        m_fillPbrRoughnessCombo->setEnabled(usePbr);
    if (m_fillPbrMetallicCombo)
        m_fillPbrMetallicCombo->setEnabled(usePbr);
    if (m_fillMetallicFactorSpin)
        m_fillMetallicFactorSpin->setEnabled(
            usePbr && m_meshSettings.fillPbr.metallicSource != FillPbrTextureSource::None);
    // PBR lights the side of a surface the viewer sees; the back-lighting modes are the plain
    // material's
    if (m_fillDisplayForm)
        m_fillDisplayForm->setRowVisible(m_fillBackLightingCombo, usePlain);
    if (m_fillPbrColorButton)
        m_fillPbrColorButton->setEnabled(usePbr && constantAlbedo);

    const bool normalEnabled =
        usePbr && m_meshSettings.fillPbr.normalSource == FillPbrTextureSource::Texture;
    if (m_fillNormalSpaceCombo)
        m_fillNormalSpaceCombo->setEnabled(normalEnabled);
    if (m_fillNormalScaleSpin)
        m_fillNormalScaleSpin->setEnabled(normalEnabled);

    const bool occlusionEnabled = usePbr && m_meshSettings.fillPbr.occlusionSource != FillPbrTextureSource::None;
    if (m_fillOcclusionStrengthSpin)
        m_fillOcclusionStrengthSpin->setEnabled(occlusionEnabled);

    const bool roughnessEnabled = usePbr && m_meshSettings.fillPbr.roughnessSource != FillPbrTextureSource::None;
    if (m_fillRoughnessFactorSpin)
        m_fillRoughnessFactorSpin->setEnabled(roughnessEnabled);
}

void RenderOverlayPanel::updateColorButtonStyle(QPushButton *button, const QColor &color)
{
    if (!button)
        return;
    button->setText(QString());
    button->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; border: 1px solid rgba(40,40,40,160); border-radius: 3px; padding: 0px; min-width: %2px; min-height: %2px; max-width: %2px; max-height: %2px; }"
        "QPushButton:hover { border-color: rgba(36,132,210,220); }")
            .arg(color.name())
            .arg(kColorButtonSize));
}

void RenderOverlayPanel::syncQualityHistogramUiState()
{
    const bool fixedRange = m_globalSettings.qualityHistogramFixedRange;

    // Whole rows, through the form, and not their widgets one by one: hiding the widgets leaves the
    // form's cached height as it was -- measured, the panel stayed at its old height after the
    // hide, and only caught up on a later layout, which is the panel hopping -- where setRowVisible
    // takes the row out of the layout and invalidates it. The two pairs trade places, so the
    // page keeps its row count and the height only moves with the content.
    if (!m_qualityHistogramForm)
        return;
    m_qualityHistogramForm->setRowVisible(
        m_qualityHistogramCenterOnZeroCheck ? m_qualityHistogramCenterOnZeroCheck->parentWidget() : nullptr,
        !fixedRange);
    m_qualityHistogramForm->setRowVisible(m_qualityHistogramPercentileCropSpin, !fixedRange);
    m_qualityHistogramForm->setRowVisible(m_qualityHistogramMinSpin, fixedRange);
    m_qualityHistogramForm->setRowVisible(m_qualityHistogramMaxSpin, fixedRange);
    updateSettingsPanelGeometry();
}

void RenderOverlayPanel::syncRenderPassUiState()
{
    auto setPassMarker = [this](QToolButton *btn, RenderPass pass) {
        if (!btn)
            return;
        const bool isTarget = (m_globalSettings.currentPass == pass);
        if (btn->property("settingsTarget").toBool() == isTarget)
            return;
        btn->setProperty("settingsTarget", isTarget);
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
        btn->update();
    };

    auto setArrowChecked = [this](QToolButton *btn, RenderPass pass) {
        if (!btn)
            return;
        const bool isTarget =
            m_globalSettings.settingsPanelVisible && (m_globalSettings.currentPass == pass);
        QSignalBlocker blocker(btn);
        btn->setChecked(isTarget);
        btn->update();
    };

    setPassMarker(m_currentMeshButton, RenderPass::CurrentMesh);
    setPassMarker(m_normalsDecoratorsButton, RenderPass::DecoratorNormals);
    setPassMarker(m_boundaryDecoratorsButton, RenderPass::DecoratorBoundary);
    setPassMarker(m_bboxButton, RenderPass::BoundingBox);
    setPassMarker(m_pointsButton, RenderPass::Points);
    setPassMarker(m_edgesButton, RenderPass::Edges);
    setPassMarker(m_wireButton, RenderPass::Wireframe);
    setPassMarker(m_fillButton, RenderPass::Fill);
    setPassMarker(m_selectionButton, RenderPass::Selection);
    setPassMarker(m_qualityHistogramButton, RenderPass::QualityHistogram);
    setPassMarker(m_clipPlaneButton, RenderPass::ClipPlane);

    setArrowChecked(m_currentMeshSettingsArrow, RenderPass::CurrentMesh);
    setArrowChecked(m_normalsDecoratorsSettingsArrow, RenderPass::DecoratorNormals);
    setArrowChecked(m_boundaryDecoratorsSettingsArrow, RenderPass::DecoratorBoundary);
    setArrowChecked(m_bboxSettingsArrow, RenderPass::BoundingBox);
    setArrowChecked(m_pointsSettingsArrow, RenderPass::Points);
    setArrowChecked(m_edgesSettingsArrow, RenderPass::Edges);
    setArrowChecked(m_wireSettingsArrow, RenderPass::Wireframe);
    setArrowChecked(m_fillSettingsArrow, RenderPass::Fill);
    setArrowChecked(m_selectionSettingsArrow, RenderPass::Selection);
    setArrowChecked(m_qualityHistogramSettingsArrow, RenderPass::QualityHistogram);
    setArrowChecked(m_clipPlaneSettingsArrow, RenderPass::ClipPlane);

    const RenderPass pass = m_globalSettings.currentPass;
    if (m_settingsTitleLabel)
        m_settingsTitleLabel->setText(passName(pass));
    if (m_applyToAllButton) {
        const bool applies = passSupportsApplyToAll(pass);
        m_applyToAllButton->setVisible(applies);
        if (applies) {
            m_applyToAllButton->setToolTip(
                tr("Apply these %1 settings to all visible layers.\n"
                   "Shift-click the %1 button to do the same without opening this panel.")
                    .arg(passName(pass)));
        }
    }
}

void RenderOverlayPanel::refillEnvironmentCombo()
{
    if (!m_environmentCombo)
        return;
    QSignalBlocker blocker(m_environmentCombo);
    m_environmentCombo->clear();
    EnvironmentRegistry &registry = EnvironmentRegistry::instance();
    for (const QString &id : registry.ids()) {
        const EnvironmentMapInfo *map = registry.info(id);
        m_environmentCombo->addItem(map->name, id);
        const QString tip = map->attribution.isEmpty()
            ? map->path
            : tr("%1\n%2").arg(map->attribution, map->path);
        m_environmentCombo->setItemData(m_environmentCombo->count() - 1, tip, Qt::ToolTipRole);
    }
    // A stored id that is not installed shows the map that is drawn in its place.
    const int index = m_environmentCombo->findData(registry.resolve(m_globalSettings.environmentId));
    if (index >= 0)
        m_environmentCombo->setCurrentIndex(index);
    m_environmentCombo->setEnabled(m_environmentCombo->count() > 0);
}

void RenderOverlayPanel::syncSceneBackgroundRows()
{
    if (!m_viewer3dForm)
        return;
    // The environment rows stay: the map lights the PBR material whatever the background.
    const bool gradient = m_globalSettings.sceneBackground == SceneBackground::Gradient;
    m_viewer3dForm->setRowVisible(m_sceneBackgroundTopColorButton->parentWidget(), gradient);
    m_viewer3dForm->setRowVisible(m_sceneBackgroundBottomColorButton->parentWidget(), gradient);
}
