#include "snapshotdialog.h"

#include "camerashot.h"
#include "filedialogdirectory.h"
#include "renderwidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QDataStream>
#include <QImageWriter>
#include <QSaveFile>
#include <QDir>
#include <QMessageBox>
#include <QResizeEvent>
#include <QSizePolicy>
#include <QPainter>
#include <QPushButton>
#include <QScopeGuard>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <cmath>

namespace {

// Floor, not a fixed size: the preview is what takes the room when the dialog is resized,
// so this is only the smallest it may shrink to.
constexpr int kMinPreviewWidth = 280;
constexpr int kMinPreviewHeight = 200;

// Drawn behind a transparent capture, so "transparent" reads as nothing rather than as
// black -- which is exactly what a plain dark panel behind it would look like.
void paintCheckerboard(QPainter &painter, const QRect &rect, int cell)
{
    const int kCell = qMax(2, cell);
    // The last row and column of cells would otherwise spill past the image.
    painter.save();
    painter.setClipRect(rect);
    painter.fillRect(rect, QColor(0x9A, 0x9A, 0x9A));
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0xC8, 0xC8, 0xC8));
    for (int y = rect.top(); y < rect.bottom(); y += kCell) {
        for (int x = rect.left(); x < rect.right(); x += kCell) {
            if (((x / kCell) + (y / kCell)) % 2 == 0)
                painter.drawRect(QRect(x, y, kCell, kCell));
        }
    }
    painter.restore();
}

} // namespace

SnapshotDialog::SnapshotDialog(RenderWidget *view, const QString &suggestedPath, QWidget *parent)
    : QDialog(parent)
    , m_view(view)
{
    setWindowTitle(tr("Save Snapshot"));

    auto *layout = new QVBoxLayout(this);

    // --- where it goes. Its own full-width row above the columns: paths are long, and in
    // the form column it showed the tail of one and nothing else.
    m_pathEdit = new QLineEdit(suggestedPath, this);
    m_pathEdit->setToolTip(tr("Where the PNG is written"));
    auto *browse = new QToolButton(this);
    browse->setText(QStringLiteral("..."));
    browse->setToolTip(tr("Choose where to save"));
    connect(browse, &QToolButton::clicked, this, &SnapshotDialog::browseForPath);
    auto *increment = new QToolButton(this);
    increment->setText(QStringLiteral("+"));
    increment->setToolTip(tr("Next file name: add one to the number at the end of the name"));
    connect(increment, &QToolButton::clicked, this, &SnapshotDialog::incrementPath);
    auto *pathRow = new QHBoxLayout();
    pathRow->addWidget(new QLabel(tr("File"), this), 0);
    pathRow->addWidget(m_pathEdit, 1);
    pathRow->addWidget(increment, 0);
    pathRow->addWidget(browse, 0);
    layout->addLayout(pathRow);

    auto *columns = new QHBoxLayout();
    layout->addLayout(columns, 1);

    auto *form = new QFormLayout();
    columns->addLayout(form, 0);

    // --- size
    const qreal dpr = view ? qMax(1.0, view->devicePixelRatioF()) : 1.0;
    const QSize base = view
        ? QSize(qMax(1, int(std::lround(double(view->width()) * dpr))),
                qMax(1, int(std::lround(double(view->height()) * dpr))))
        : QSize(1024, 768);
    m_aspect = (base.height() > 0) ? (double(base.width()) / double(base.height())) : 1.0;

    m_widthSpin = new QSpinBox(this);
    m_widthSpin->setRange(64, 16384);
    m_widthSpin->setValue(base.width());
    m_widthSpin->setSuffix(tr(" px"));
    m_heightSpin = new QSpinBox(this);
    m_heightSpin->setRange(64, 16384);
    m_heightSpin->setValue(base.height());
    m_heightSpin->setSuffix(tr(" px"));
    m_lockAspect = new QCheckBox(tr("Lock aspect ratio"), this);
    m_lockAspect->setChecked(true);
    form->addRow(tr("Width"), m_widthSpin);
    form->addRow(tr("Height"), m_heightSpin);
    form->addRow(QString(), m_lockAspect);

    // Presets fill both fields, which stay editable afterwards. Two rows of three, so the
    // form column does not grow wider than the spin boxes above them.
    struct Preset { const char *label; int width; int height; };
    static const Preset kPresets[] = {
        {"2048²", 2048, 2048}, {"4096²", 4096, 4096}, {"8192²", 8192, 8192},
        {"HD", 1920, 1080},         {"4K", 3840, 2160},         {"8K", 7680, 4320},
    };
    auto *presetGrid = new QGridLayout();
    presetGrid->setSpacing(4);
    int presetIndex = 0;
    for (const Preset &p : kPresets) {
        auto *button = new QToolButton(this);
        button->setText(QString::fromUtf8(p.label));
        button->setToolTip(tr("%1 × %2 px").arg(p.width).arg(p.height));
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(button, &QToolButton::clicked, this, [this, p] { applySizePreset(p.width, p.height); });
        presetGrid->addWidget(button, presetIndex / 3, presetIndex % 3);
        ++presetIndex;
    }
    form->addRow(tr("Presets"), presetGrid);

    // Frame Scene from Here for the image alone, which can also take the scene's shape: the
    // camera turns about its viewpoint and zooms, so that the scene touches all four sides.
    m_fitCheck = new QCheckBox(tr("Fit the image to the scene"), this);
    const bool grid = view && view->renderSettings().layerArrangement == LayerArrangement::Grid;
    m_fitCheck->setEnabled(view && !grid);
    m_fitCheck->setToolTip(
        grid ? tr("Not with the layers arranged in a grid.")
             : tr("Turns the camera about its viewpoint and zooms, as View > Frame Scene from Here "
                  "does, so that the visible layers fill the image exactly, and gives the image "
                  "their shape. The view's own camera does not move."));
    form->addRow(tr("Framing"), m_fitCheck);

    // --- background
    m_backgroundCombo = new QComboBox(this);
    m_backgroundCombo->addItem(tr("Transparent"), int(Background::Transparent));
    m_backgroundCombo->addItem(tr("Current"), int(Background::Current));
    m_backgroundCombo->addItem(tr("White"), int(Background::White));
    m_backgroundCombo->addItem(tr("Black"), int(Background::Black));
    m_backgroundCombo->setCurrentIndex(0); // transparent by default
    m_backgroundCombo->setToolTip(
        tr("The viewport's gradient is what makes a screenshot hard to reuse, so a snapshot "
           "defaults to no background at all."));
    form->addRow(tr("Background"), m_backgroundCombo);

    // --- gizmos
    m_gizmosCheck = new QCheckBox(tr("Include gizmos and highlights"), this);
    m_gizmosCheck->setChecked(false);
    m_gizmosCheck->setToolTip(
        tr("The trackball sphere and the current-layer outline are there to work with, not "
           "to publish, so they are left out by default."));
    form->addRow(tr("Gizmos"), m_gizmosCheck);

    // The layer grid's tile shape, chosen for this snapshot alone: "Match snapshot" only has a
    // meaning here, where the image drawn is not the window. It starts from the view's own
    // setting and is not written back to it.
    m_gridTileShapeCombo = new QComboBox(this);
    m_gridTileShapeCombo->addItem(tr("Square"), int(GridTileShape::Square));
    m_gridTileShapeCombo->addItem(tr("Match window"), int(GridTileShape::MatchWindow));
    m_gridTileShapeCombo->addItem(tr("Match snapshot"), int(GridTileShape::MatchSnapshot));
    m_gridTileShapeCombo->setToolTip(
        tr("Shape of each tile when the layers are arranged in a grid. Square aims for square "
           "tiles; Match window gives them the shape of the window you are looking at; Match "
           "snapshot gives them the shape of this image."));
    if (view) {
        const int at = m_gridTileShapeCombo->findData(int(view->renderSettings().gridTileShape));
        m_gridTileShapeCombo->setCurrentIndex(qMax(0, at));
        m_gridTileShapeCombo->setEnabled(
            view->renderSettings().layerArrangement == LayerArrangement::Grid);
    }
    form->addRow(tr("Grid tile ratio"), m_gridTileShapeCombo);
    m_gridCaptionsCheck = new QCheckBox(tr("Name each tile of the layer grid"), this);
    m_gridCaptionsCheck->setToolTip(
        tr("Writes each layer's name under its tile, as it appears in the view."));
    if (view) {
        m_gridCaptionsCheck->setChecked(view->renderSettings().showGridCaptions);
        m_gridCaptionsCheck->setEnabled(
            view->renderSettings().layerArrangement == LayerArrangement::Grid);
    }
    form->addRow(tr("Grid captions"), m_gridCaptionsCheck);

    // The camera that took the picture is already known here, which is why this lives in the
    // dialog rather than as a separate command that had to guess size and settings.
    m_rasterCheck = new QCheckBox(tr("Add to the project as a raster layer"), this);
    m_rasterCheck->setToolTip(
        tr("Adds this image, with the camera that produced it, as a raster layer. "
           "Leave the file name empty to add the raster without writing a PNG."));
    form->addRow(tr("Raster"), m_rasterCheck);

    m_depthCheck = new QCheckBox(tr("Export depth and foreground mask"), this);
    m_depthCheck->setEnabled(view && view->canCaptureSnapshotDepth());
    m_depthCheck->setToolTip(m_depthCheck->isEnabled()
        ? tr("Save floating-point depth in model units and a mask next to the color PNG.")
        : tr("Depth export requires a single 3D view."));
    form->addRow(tr("Depth"), m_depthCheck);
    m_normalsCheck = new QCheckBox(tr("Include view-space normals"), this);
    m_normalsCheck->setEnabled(false);
    m_normalsCheck->setToolTip(tr("Save signed floating-point XYZ normals with the same foreground mask."));
    connect(m_depthCheck, &QCheckBox::toggled, m_normalsCheck, &QCheckBox::setEnabled);
    form->addRow(QString(), m_normalsCheck);

    // --- preview
    auto *previewColumn = new QVBoxLayout();
    columns->addLayout(previewColumn, 1);
    previewColumn->addWidget(new QLabel(tr("Preview"), this), 0);
    m_previewLabel = new QLabel(this);
    m_previewLabel->setMinimumSize(kMinPreviewWidth, kMinPreviewHeight);
    m_previewLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_previewLabel->setFrameShape(QFrame::StyledPanel);
    m_previewLabel->setAlignment(Qt::AlignCenter);
    previewColumn->addWidget(m_previewLabel, 1);

    // The form is as tall as its rows; the preview takes everything else, so enlarging the
    // dialog enlarges the picture rather than the empty space around the controls.
    form->setSizeConstraint(QLayout::SetMinimumSize);

    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, Qt::Horizontal, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &SnapshotDialog::onSaveRequested);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // Aspect lock, which has to guard against the two spin boxes driving each other.
    connect(m_widthSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int w) {
        if (m_lockAspect->isChecked() && !m_resizingFromLock && m_aspect > 0.0) {
            m_resizingFromLock = true;
            m_heightSpin->setValue(qMax(64, int(std::lround(double(w) / m_aspect))));
            m_resizingFromLock = false;
        }
        schedulePreview();
    });
    connect(m_heightSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int h) {
        if (m_lockAspect->isChecked() && !m_resizingFromLock) {
            m_resizingFromLock = true;
            m_widthSpin->setValue(qMax(64, int(std::lround(double(h) * m_aspect))));
            m_resizingFromLock = false;
        }
        schedulePreview();
    });
    connect(m_backgroundCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int) { schedulePreview(); });
    connect(m_gizmosCheck, &QCheckBox::toggled, this, [this](bool) { schedulePreview(); });
    // Fitted, the image has the scene's shape: the aspect is locked to it, and the size so far
    // becomes the box the image fits in.
    connect(m_fitCheck, &QCheckBox::toggled, this, [this](bool on) {
        // Worked out the first time it is asked for, not when the dialog opens: it reads every
        // visible vertex, and the view cannot move while the dialog is open.
        if (on && !m_fitted) {
            float aspect = 0.0f;
            const ViewTrackball::EyeFraming fit = m_view->fitSceneFromEye(m_fittedCamera, aspect, true);
            if (fit != ViewTrackball::EyeFraming::Framed) {
                const QSignalBlocker block(m_fitCheck);
                m_fitCheck->setChecked(false);
                m_fitCheck->setEnabled(false);
                m_fitCheck->setToolTip(ViewTrackball::eyeFramingText(fit));
                QToolTip::showText(m_fitCheck->mapToGlobal(m_fitCheck->rect().bottomLeft()),
                                   m_fitCheck->toolTip(), m_fitCheck);
                return;
            }
            m_fittedAspect = aspect;
            m_fitted = true;
        }
        m_lockAspect->setEnabled(!on);
        if (on) {
            m_aspectBeforeFit = m_aspect;
            m_aspect = m_fittedAspect;
            m_lockAspect->setChecked(true);
            applySizePreset(m_widthSpin->value(), m_heightSpin->value());
        } else {
            applySizePreset(m_widthSpin->value(),
                            qMax(64, int(std::lround(double(m_widthSpin->value()) / m_aspectBeforeFit))));
        }
        schedulePreview();
    });
    connect(m_gridTileShapeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int) { schedulePreview(); });
    connect(m_gridCaptionsCheck, &QCheckBox::toggled, this, [this](bool) { schedulePreview(); });

    schedulePreview();
}

void SnapshotDialog::applySizePreset(int width, int height)
{
    if (fitToScene()) {
        // The image has the scene's shape, so the preset is the box it has to fit in. The
        // height is rounded down, so that rounding never cuts into the scene at the sides.
        width = qMax(64, std::min(width, int(double(height) * m_aspect)));
        height = qMax(64, int(double(width) / m_aspect));
    } else {
        // The lock keeps the preset's ratio, which is what "lock" means once you have chosen one.
        m_aspect = double(width) / double(height);
    }
    // Set both fields directly: with the lock on, going through the spin boxes' own
    // handlers would make the second value overwrite the first.
    m_resizingFromLock = true;
    m_widthSpin->setValue(width);
    m_heightSpin->setValue(height);
    m_resizingFromLock = false;
}

QString SnapshotDialog::targetPath() const
{
    QString path = m_pathEdit->text().trimmed();
    if (!path.isEmpty() && !path.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive))
        path += QStringLiteral(".png");
    return path;
}

QSize SnapshotDialog::snapshotSize() const
{
    return QSize(m_widthSpin->value(), m_heightSpin->value());
}

SnapshotDialog::Background SnapshotDialog::background() const
{
    return static_cast<Background>(m_backgroundCombo->currentData().toInt());
}

bool SnapshotDialog::includeGizmos() const
{
    return m_gizmosCheck->isChecked();
}

bool SnapshotDialog::addAsRaster() const
{
    return m_rasterCheck->isChecked();
}

bool SnapshotDialog::exportDepth() const
{
    return m_depthCheck->isChecked();
}

bool SnapshotDialog::exportNormals() const
{
    return exportDepth() && m_normalsCheck->isChecked();
}

static QString normalsPath(const QString &colorPath)
{
    return colorPath.chopped(4) + QStringLiteral("-normals.pfm");
}

static QString depthPath(const QString &colorPath)
{
    return colorPath.chopped(4) + QStringLiteral("-depth.pfm");
}

static QString maskPath(const QString &colorPath)
{
    return colorPath.chopped(4) + QStringLiteral("-mask.png");
}

// PFM stores float32 rows bottom to top. A scale of -1 specifies
// little-endian data in the original units. PF stores three floats per pixel.
static bool writePfm(QSaveFile &file, const QSize &size, int channels,
                     const std::vector<float> &values, QString *error)
{
    if (!file.open(QIODevice::WriteOnly)) {
        *error = file.errorString();
        return false;
    }
    const QByteArray header = QByteArray(channels == 1 ? "Pf\n" : "PF\n")
        + QByteArray::number(size.width()) + ' ' + QByteArray::number(size.height()) + "\n-1.0\n";
    if (file.write(header) != header.size()) {
        *error = file.errorString();
        return false;
    }
    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);
    const int rowSize = size.width() * channels;
    for (int y = size.height() - 1; y >= 0; --y) {
        const float *row = values.data() + size_t(y) * rowSize;
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
        const int rowBytes = rowSize * sizeof(float);
        if (out.writeRawData(reinterpret_cast<const char *>(row), rowBytes) != rowBytes) {
            *error = file.errorString();
            return false;
        }
#else
        for (int x = 0; x < rowSize; ++x)
            out << row[x];
#endif
    }
    if (out.status() != QDataStream::Ok) {
        *error = file.errorString();
        return false;
    }
    return true;
}

bool SnapshotDialog::saveDepth(const SnapshotDepth &depth, const QString &cameraJson,
                               QString *error) const
{
    const QString png = targetPath();
    QSaveFile pfm(depthPath(png));
    QSaveFile normalFile(normalsPath(png));
    QSaveFile maskFile(maskPath(png));
    if (!writePfm(pfm, depth.mask.size(), 1, depth.values, error)
        || (exportNormals() && !writePfm(normalFile, depth.mask.size(), 3, depth.normals, error)))
        return false;
    if (!maskFile.open(QIODevice::WriteOnly)) {
        *error = maskFile.errorString();
        return false;
    }

    QImage mask = depth.mask;
    mask.setText(QStringLiteral("MeshLab.CameraTrackballState"), cameraJson);
    QImageWriter writer(&maskFile, "png");
    if (!writer.write(mask)) {
        *error = writer.errorString();
        return false;
    }
    if (!pfm.commit()) {
        *error = pfm.errorString();
        return false;
    }
    if (exportNormals() && !normalFile.commit()) {
        *error = normalFile.errorString();
        return false;
    }
    if (!maskFile.commit()) {
        *error = maskFile.errorString();
        return false;
    }
    return true;
}

bool SnapshotDialog::fitToScene() const
{
    return m_fitCheck->isChecked();
}

QImage SnapshotDialog::capture(const QSize &size, QString *errorMessage, CameraShot *shot,
                               QString *cameraJson, SnapshotDepth *depth) const
{
    if (!m_view) {
        if (errorMessage)
            *errorMessage = tr("No view to capture.");
        return QImage();
    }
    if (m_capturing) {
        // Re-entered from the event loop the capture below is spinning. Refusing is right:
        // the settings save/restore around it is not re-entrant, and whoever asked is a
        // preview refresh that the one already running is about to make current anyway.
        if (errorMessage)
            *errorMessage = tr("A capture is already in progress.");
        return QImage();
    }
    m_capturing = true;
    const auto done = qScopeGuard([this] { m_capturing = false; });

    // White, black and "no gizmos" are all just render settings, so the capture is taken
    // with a temporarily modified copy and the view's own settings put back afterwards.
    // Transparency is not a setting -- it skips the background quad and clears to alpha 0 --
    // so it goes through renderOffscreenToImage's own flag.
    const RenderSettings saved = m_view->renderSettings();
    RenderSettings capture = saved;
    const Background mode = background();
    // White and black are flat gradients, so they replace an environment background too.
    if (mode == Background::White || mode == Background::Black)
        capture.sceneBackground = SceneBackground::Gradient;
    if (mode == Background::White) {
        capture.sceneBackgroundTopColor = Qt::white;
        capture.sceneBackgroundBottomColor = Qt::white;
    } else if (mode == Background::Black) {
        capture.sceneBackgroundTopColor = Qt::black;
        capture.sceneBackgroundBottomColor = Qt::black;
    }
    capture.gridTileShape = static_cast<GridTileShape>(m_gridTileShapeCombo->currentData().toInt());
    capture.showGridCaptions = m_gridCaptionsCheck->isChecked();
    if (!includeGizmos()) {
        capture.showTrackballGizmo = false;
        capture.highlightCurrentMesh = false;
        capture.showViewCameras = false;
    }

    // The fitted camera is lent to the view for the capture, as the settings are, without
    // telling the views that follow this one's camera.
    const ViewTrackball::State savedCamera = m_view->trackballState();
    if (fitToScene())
        m_view->applySynchronizedTrackballState(m_fittedCamera);
    m_view->setRenderSettings(capture);
    const QImage image =
        m_view->renderOffscreenToImage(size, mode == Background::Transparent, errorMessage,
                                      depth, depth && exportNormals());
    if (shot && !image.isNull())
        *shot = m_view->cameraShotForViewport(image.size());
    if (cameraJson)
        *cameraJson = ViewTrackball::cameraStateJson(m_view->trackballState(), image.size());
    m_view->setRenderSettings(saved);
    if (fitToScene())
        m_view->applySynchronizedTrackballState(savedCamera);
    return image;
}

void SnapshotDialog::schedulePreview()
{
    // Spin boxes emit per keystroke and the aspect lock makes each change emit twice, so
    // coalesce: one capture once the values settle, not one per edit.
    if (m_previewPending)
        return;
    m_previewPending = true;
    QTimer::singleShot(120, this, [this] {
        m_previewPending = false;
        refreshPreview();
    });
}

void SnapshotDialog::refreshPreview()
{
    if (!m_previewLabel)
        return;
    if (m_capturing) {
        schedulePreview(); // try again once the running capture finishes
        return;
    }

    // Everything here is in DEVICE pixels, with the ratio applied only when the finished
    // pixmap is handed to the label. Mixing the two is what left the preview drawn at half
    // size in a corner: grabFramebuffer() tags its result with the widget's device pixel
    // ratio, so drawImage() was placing a 2x image at 1x coordinates and halving it.
    const qreal dpr = qMax(1.0, devicePixelRatioF());
    const QSize logical = m_previewLabel->size();
    const QSize device = (QSizeF(logical) * dpr).toSize();
    if (device.isEmpty())
        return;

    QPixmap canvas(device);
    canvas.setDevicePixelRatio(1.0);
    canvas.fill(Qt::transparent);
    QPainter painter(&canvas);
    const QRect area(QPoint(0, 0), device);

    // The surround is a neutral mid tone, never the snapshot's own background: filled with
    // the window colour, a white snapshot vanished into it, and a checkerboard across the
    // whole area hid where a transparent one ended -- so the aspect ratio being chosen could
    // not be seen for either. The checkerboard now covers the image alone, and a frame marks
    // its edge whatever the image holds there.
    painter.fillRect(area, m_previewLabel->palette().color(QPalette::Mid));

    // Capture at the preview's own size with the requested aspect, so what is shown is
    // framed exactly as the file will be.
    QSize captureSize = snapshotSize().scaled(device, Qt::KeepAspectRatio);
    captureSize = captureSize.expandedTo(QSize(64, 64));

    QString error;
    QImage shot = capture(captureSize, &error);
    if (shot.isNull()) {
        painter.setPen(m_previewLabel->palette().color(QPalette::Mid));
        QFont f = painter.font();
        f.setPointSizeF(f.pointSizeF() * dpr);
        painter.setFont(f);
        painter.drawText(area, Qt::AlignCenter, tr("Preview unavailable"));
    } else {
        shot.setDevicePixelRatio(1.0);
        // Inset by the frame, so its line stays inside the preview on the sides the image
        // would otherwise touch.
        const int frame = qMax(1, int(std::lround(dpr)));
        const QSize room = device - QSize(4 * frame, 4 * frame);
        QImage scaled = shot.scaled(room.expandedTo(QSize(1, 1)), Qt::KeepAspectRatio,
                                    Qt::SmoothTransformation);
        scaled.setDevicePixelRatio(1.0);
        const QRect image(QPoint((device.width() - scaled.width()) / 2,
                                 (device.height() - scaled.height()) / 2),
                          scaled.size());
        if (background() == Background::Transparent)
            paintCheckerboard(painter, image, int(std::lround(8.0 * dpr)));
        painter.drawImage(image.topLeft(), scaled);
        // Four strips just outside the image, rather than a pen, whose width straddles the
        // edge and would cover the image's outermost pixels.
        const QColor edge = m_previewLabel->palette().color(QPalette::Shadow);
        const QRect outer = image.adjusted(-frame, -frame, frame, frame);
        painter.fillRect(QRect(outer.left(), outer.top(), outer.width(), frame), edge);
        painter.fillRect(QRect(outer.left(), image.bottom() + 1, outer.width(), frame), edge);
        painter.fillRect(QRect(outer.left(), image.top(), frame, image.height()), edge);
        painter.fillRect(QRect(image.right() + 1, image.top(), frame, image.height()), edge);
    }
    painter.end();

    canvas.setDevicePixelRatio(dpr);
    m_previewLabel->setPixmap(canvas);
}

void SnapshotDialog::resizeEvent(QResizeEvent *e)
{
    QDialog::resizeEvent(e);
    // The preview is a capture at the size of the area it is shown in, so growing the
    // dialog has to re-take it rather than upscale what was already there. Debounced, since
    // a drag on the window edge delivers a resize per pixel.
    schedulePreview();
}

void SnapshotDialog::onSaveRequested()
{
    const QString path = targetPath();
    if (path.isEmpty()) {
        // No file is fine when the image is only wanted as a raster layer.
        if (addAsRaster() && !exportDepth()) {
            accept();
            return;
        }
        QMessageBox::warning(this, tr("Save Snapshot"),
                             exportDepth() ? tr("Enter a file name to export depth.")
                                           : tr("Enter a file name for the snapshot, or choose to add it "
                                                "as a raster layer."));
        m_pathEdit->setFocus();
        return;
    }

    QStringList paths{path};
    if (exportDepth())
        paths << depthPath(path) << maskPath(path);
    if (exportNormals())
        paths << normalsPath(path);
    QStringList existing;
    for (const QString &filePath : paths) {
        const QFileInfo info(filePath);
        if (info.isDir()) {
            QMessageBox::warning(
                this, tr("Save Snapshot"),
                tr("'%1' is a folder. Give the snapshot a file name inside it.")
                    .arg(QDir::toNativeSeparators(filePath)));
            m_pathEdit->setFocus();
            return;
        }
        if (info.exists() || info.isSymLink())
            existing << QDir::toNativeSeparators(filePath);
    }
    if (!existing.isEmpty()
        && QMessageBox::question(this, tr("Overwrite?"),
                                 tr("Replace these existing snapshot files?\n\n%1")
                                     .arg(existing.join(u'\n')),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes)
        return;

    const QDir parent = QFileInfo(path).absoluteDir();
    if (!parent.exists()) {
        QMessageBox::warning(this, tr("Save Snapshot"),
                             tr("The folder '%1' does not exist.")
                                 .arg(QDir::toNativeSeparators(parent.path())));
        m_pathEdit->setFocus();
        return;
    }

    accept();
}

void SnapshotDialog::incrementPath()
{
    // Works on the text as typed, which may not have its ".png" yet; only a real
    // ".png" is set aside, so a name like "run.3" keeps its 3 for the increment.
    QString path = m_pathEdit->text().trimmed();
    if (path.isEmpty())
        return;
    QString suffix;
    if (path.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) {
        suffix = path.right(4);
        path.chop(4);
    }

    // The digits at the end are incremented keeping their width ("007" -> "008"); a name
    // without any gets "_2", the second of that name.
    int digits = 0;
    while (digits < path.size() && path.at(path.size() - 1 - digits).isDigit())
        ++digits;
    if (digits == 0) {
        path += QStringLiteral("_2");
    } else {
        const QString number = path.right(digits);
        const QString next = QString::number(number.toLongLong() + 1).rightJustified(digits, QLatin1Char('0'));
        path = path.left(path.size() - digits) + next;
    }
    m_pathEdit->setText(path + suffix);
}

void SnapshotDialog::browseForPath()
{
    const QString chosen = QFileDialog::getSaveFileName(
        this,
        tr("Save Snapshot"),
        m_pathEdit->text().trimmed(),
        tr("PNG Image (*.png)"));
    if (chosen.isEmpty())
        return;
    m_pathEdit->setText(chosen);
}
