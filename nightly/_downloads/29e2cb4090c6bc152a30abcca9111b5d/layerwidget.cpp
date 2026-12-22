#include "filedialogdirectory.h"
#include "textureassociationutils.h"
#include "layerwidget.h"
#include "document.h"
#include "meshscalars.h"
#include "preferences.h"
#include <wrap/io_trimesh/io_mask.h>
#include <vcg/complex/allocate.h>
#include <vcg/complex/algorithms/clean.h>
#include <vcg/complex/algorithms/update/selection.h>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QCryptographicHash>
#include <QStandardPaths>
#include <QDateTime>
#include <QHash>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QLineEdit>
#include <QShortcut>
#include <QSlider>
#include <QImageReader>
#include <QImageWriter>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QMetaObject>
#include <QApplication>
#include <QBuffer>
#include <QHelpEvent>
#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QQuaternion>
#include <QMatrix3x3>
#include <QPainter>
#include <QPixmap>
#include <QRegion>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QStackedWidget>
#include <QSplitter>
#include <QStyleOptionViewItem>
#include <QToolButton>
#include <QToolTip>
#include <set>
#include <typeindex>
#include <functional>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
constexpr int kFirstColumnMinWidth = 56;
constexpr int kFirstColumnPadding = 10;
constexpr int kFirstColumnTreePadding = 28;
constexpr int kRoleLayerKind = Qt::UserRole;
constexpr int kRoleMeshIndex = Qt::UserRole + 1;
constexpr int kRoleMeshId = Qt::UserRole + 2;
constexpr int kRoleRasterIndex = Qt::UserRole + 3;
constexpr int kRoleRasterId = Qt::UserRole + 4;
constexpr int kRolePlaneIndex = Qt::UserRole + 5;
constexpr int kRoleTextureIndex = Qt::UserRole + 6;
// A scalar row: its MeshScalars::Element, and its name.
constexpr int kRoleScalarElement = Qt::UserRole + 7;
constexpr int kRoleScalarName = Qt::UserRole + 8;
const QKeySequence kDuplicateLayerShortcut(Qt::CTRL | Qt::Key_D);
constexpr int kLayerKindMesh = 1;
constexpr int kLayerKindRaster = 2;

// The custom attributes that are not scalars: float ones are, and have rows of their own.
struct MeshCustomAttributeInfo {
    QStringList vertexInts;
    QStringList vertexColors;
    QStringList vertexPoints;
    QStringList faceInts;
    QStringList faceColors;
    QStringList facePoints;

    int vertexCount() const
    {
        return vertexInts.size() + vertexColors.size() + vertexPoints.size();
    }
    int faceCount() const
    {
        return faceInts.size() + faceColors.size() + facePoints.size();
    }
};

struct LayerTextureInfo {
    QString displayName;
    QString path;
    QStringList usage;
    QImage image;       // in-memory texture (e.g. a generated dummy) when there is no file
    int assetIndex = -1; // index into MeshEntry::textureAssets, -1 when unknown
};

std::vector<LayerTextureInfo> collectLayerTextures(const Document::MeshEntry &entry);

// Use words for stored state so no dot convention has to be remembered, including
// when the current row is highlighted. Shared by meshes, textures and raster planes.
QString storedMark(Document::StoredState state)
{
    switch (state) {
    case Document::StoredState::Stored: return QObject::tr("Saved");
    case Document::StoredState::Changed: return QObject::tr("Modified");
    case Document::StoredState::NotStored: break;
    }
    return QObject::tr("Not saved");
}

// The width of the right-hand area a layer row keeps for its storedMark: the widest of them,
// so that the label does not move when it changes.
int storedMarkWidth(const QFontMetrics &fm)
{
    return std::max({fm.horizontalAdvance(storedMark(Document::StoredState::Stored)),
                     fm.horizontalAdvance(storedMark(Document::StoredState::Changed)),
                     fm.horizontalAdvance(storedMark(Document::StoredState::NotStored))});
}

QString storedTip(Document::StoredState state, const QString &path)
{
    const QString file = QDir::toNativeSeparators(path);
    switch (state) {
    case Document::StoredState::Stored:
        return file.isEmpty() ? QObject::tr("Saved inside its mesh file") : QObject::tr("Saved in %1").arg(file);
    case Document::StoredState::Changed:
        return QObject::tr("Changes not saved -- %1").arg(file);
    case Document::StoredState::NotStored: break;
    }
    return QObject::tr("Not saved yet");
}

// A rebuild empties a tree and fills it again, which sends it to the top, and then makes the
// current layer current again, which scrolls to that layer: the list would jump whenever anything
// in it changed -- a scroll up to switch an early layer, with the current one at the end, was undone
// at once. So a rebuild puts the list back where it was, unless the current layer is one that was
// not there before, which is brought into view.
QPoint scrollPosition(const QAbstractScrollArea *view)
{
    return { view->horizontalScrollBar()->value(), view->verticalScrollBar()->value() };
}

void restoreScrollPosition(QAbstractItemView *view, const QPoint &position)
{
    view->doItemsLayout();   // so that the scroll bars have the new ranges before they are set
    view->horizontalScrollBar()->setValue(position.x());
    view->verticalScrollBar()->setValue(position.y());
}

// The row's visibility check mark, with the modifier-key clicks on it -- Ctrl hides the others,
// Alt shows the others, Shift inverts all -- intercepted in editorEvent and routed to the provided
// callback instead of toggling the item's own check state. It also shades the rows of a visibility
// set being previewed.
class EyeCheckDelegate : public QStyledItemDelegate
{
public:
    enum class EyeAction { HideOthers, ShowOthers, InvertAll };
    using ModifierCallback = std::function<void(const QModelIndex &, EyeAction)>;

    EyeCheckDelegate(ModifierCallback cb, QObject *parent = nullptr)
        : QStyledItemDelegate(parent), m_modifierCb(std::move(cb)) {}

    // Whether a cell is shaded as part of the visibility set being previewed. Painted here rather
    // than set as a background on the items, which would send itemChanged through the panel and
    // re-sort a sorted table.
    std::function<bool(const QModelIndex &)> previewed;

    // Intercept mouse-press/release events that land on the eye icon area.
    bool editorEvent(QEvent *event, QAbstractItemModel *model,
                     const QStyleOptionViewItem &option,
                     const QModelIndex &index) override
    {
        if (event->type() != QEvent::MouseButtonPress
            && event->type() != QEvent::MouseButtonRelease)
            return QStyledItemDelegate::editorEvent(event, model, option, index);

        auto *me = static_cast<QMouseEvent *>(event);
        const Qt::KeyboardModifiers mods = me->modifiers();
        const bool hasModifier = (mods & (Qt::ShiftModifier | Qt::AltModifier | Qt::ControlModifier)) != 0;
        if (!hasModifier && event->type() == QEvent::MouseButtonRelease && m_modifierPressed) {
            // Consume the release following a consumed modifier press
            m_modifierPressed = false;
            return true;
        }
        if (!hasModifier) {
            m_modifierPressed = false;
            return QStyledItemDelegate::editorEvent(event, model, option, index);
        }

        // Determine whether the click lands on the eye icon.
        const QStyle *style = option.widget ? option.widget->style() : QApplication::style();
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QRect checkRect = style->subElementRect(
            QStyle::SE_ItemViewItemCheckIndicator, &opt, option.widget);
        if (!checkRect.contains(me->pos()))
            return QStyledItemDelegate::editorEvent(event, model, option, index);

        // Modifier-click on eye: invoke callback, do NOT toggle this item.
        if (event->type() == QEvent::MouseButtonPress && m_modifierCb) {
            m_modifierPressed = true;
            EyeAction action;
            if (mods & Qt::ShiftModifier)
                action = EyeAction::InvertAll;
            else if (mods & Qt::AltModifier)
                action = EyeAction::ShowOthers;
            else // Qt::ControlModifier == Command on macOS
                action = EyeAction::HideOthers;
            m_modifierCb(index, action);
        }
        return true; // consumed
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        if (previewed && previewed(index)) {
            QColor shade = option.palette.color(QPalette::Highlight);
            shade.setAlpha(60);
            painter->fillRect(option.rect, shade);
        }
        // A layer's visibility is the style's own small check mark; the eye is above the list.
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString status = index.data(Qt::AccessibleDescriptionRole).toString();
        if (!status.isEmpty()) {
            // Mesh names span the tree's detail columns. Reserve a separate, aligned
            // status area instead of adding the label to the name or changing those columns.
            const QWidget *widget = opt.widget;
            QStyle *style = widget ? widget->style() : QApplication::style();
            style->drawPrimitive(QStyle::PE_PanelItemViewItem, &opt, painter, widget);
            QFont statusFont = opt.font;
            statusFont.setBold(false);
            const QFontMetrics fm(statusFont);
            const int width = storedMarkWidth(fm);
            const QRect statusRect(opt.rect.right() - width - 8, opt.rect.top(),
                                   width, opt.rect.height());
            painter->save();
            painter->setFont(statusFont);
            style->drawItemText(painter, statusRect, Qt::AlignLeft | Qt::AlignVCenter,
                                opt.palette, opt.state & QStyle::State_Enabled, status,
                                opt.state & QStyle::State_Selected ? QPalette::HighlightedText
                                                                  : QPalette::Text);
            painter->restore();
            opt.rect.setRight(statusRect.left() - 8);
        }
        if (!(opt.features & QStyleOptionViewItem::HasCheckIndicator)) {
            QStyledItemDelegate::paint(painter, opt, index);
            return;
        }
        // Qt 6.12.0's macOS style draws a check box only once per paint into a widget: the first
        // row's appears, a little left of its place, and the others are blank, though a click
        // still toggles them. Drawn into a pixmap of its own each time, it is right, so each state
        // is drawn once into a pixmap and the pixmap is painted in every row. The item is still
        // drawn with its check indicator, so that the icon and the text keep their places, but
        // clipped out of the strip up to the end of the check box, whose background is drawn
        // first. Any style draws the same this way.
        const QWidget *widget = opt.widget;
        QStyle *style = widget ? widget->style() : QApplication::style();
        const QRect checkRect = style->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &opt, widget);
        const Qt::CheckState checkState = opt.checkState;
        style->drawPrimitive(QStyle::PE_PanelItemViewItem, &opt, painter, widget);
        painter->save();
        QRegion clip(opt.rect);
        clip -= QRect(opt.rect.left(), opt.rect.top(), checkRect.right() + 1 - opt.rect.left(), opt.rect.height());
        painter->setClipRegion(clip, Qt::IntersectClip);
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);
        painter->restore();

        const qreal dpr = painter->device()->devicePixelRatioF();
        const bool enabled = opt.state & QStyle::State_Enabled;
        const QString key = QStringLiteral("%1/%2x%3/%4/%5/%6")
                                .arg(int(checkState)).arg(checkRect.width()).arg(checkRect.height())
                                .arg(dpr).arg(opt.palette.cacheKey()).arg(enabled);
        QPixmap &pixmap = m_checkPixmaps[key];
        if (pixmap.isNull()) {
            pixmap = QPixmap(checkRect.size() * dpr);
            pixmap.setDevicePixelRatio(dpr);
            pixmap.fill(Qt::transparent);
            QPainter pixmapPainter(&pixmap);
            QStyleOptionViewItem check = opt;
            check.rect = QRect(QPoint(0, 0), checkRect.size());
            check.state &= ~(QStyle::State_HasFocus | QStyle::State_Selected | QStyle::State_On
                             | QStyle::State_Off | QStyle::State_NoChange);
            check.state |= checkState == Qt::Checked     ? QStyle::State_On
                         : checkState == Qt::Unchecked   ? QStyle::State_Off
                                                         : QStyle::State_NoChange;
            style->drawPrimitive(QStyle::PE_IndicatorItemViewItemCheck, &check, &pixmapPainter, widget);
        }
        painter->drawPixmap(checkRect.topLeft(), pixmap);
    }

private:
    ModifierCallback m_modifierCb;
    bool m_modifierPressed = false;
    mutable QHash<QString, QPixmap> m_checkPixmaps;
};

// By the type recorded at creation: VCGLib's own lookup matches by size, so a float, an int
// and a color would all pass for one another.
template<typename T>
QStringList attributeNamesOfType(const std::set<vcg::PointerToAttribute> &attributes)
{
    QStringList out;
    for (const vcg::PointerToAttribute &a : attributes) {
        if (!a._name.empty() && a._type == std::type_index(typeid(T)))
            out.push_back(QString::fromStdString(a._name));
    }
    out.sort(Qt::CaseInsensitive);
    return out;
}

MeshCustomAttributeInfo collectCustomAttributes(const VCGMesh &mesh)
{
    MeshCustomAttributeInfo attrs;
    attrs.vertexInts = attributeNamesOfType<int>(mesh.vert_attr);
    attrs.vertexColors = attributeNamesOfType<vcg::Color4b>(mesh.vert_attr);
    attrs.vertexPoints = attributeNamesOfType<vcg::Point3f>(mesh.vert_attr);
    attrs.faceInts = attributeNamesOfType<int>(mesh.face_attr);
    attrs.faceColors = attributeNamesOfType<vcg::Color4b>(mesh.face_attr);
    attrs.facePoints = attributeNamesOfType<vcg::Point3f>(mesh.face_attr);
    return attrs;
}

QString ownerAttributeSummary(
    const QStringList &ints,
    const QStringList &colors,
    const QStringList &points)
{
    QStringList parts;
    if (!ints.isEmpty())
        parts << QObject::tr("I[%1]").arg(ints.join(QStringLiteral(", ")));
    if (!colors.isEmpty())
        parts << QObject::tr("C[%1]").arg(colors.join(QStringLiteral(", ")));
    if (!points.isEmpty())
        parts << QObject::tr("P[%1]").arg(points.join(QStringLiteral(", ")));
    return parts.join(QStringLiteral("  "));
}

QString ownerAttributeTooltip(
    const QString &ownerLabel,
    const QStringList &ints,
    const QStringList &colors,
    const QStringList &points)
{
    QStringList lines;
    lines << QObject::tr("%1 custom attributes:").arg(ownerLabel);
    if (!ints.isEmpty())
        lines << QObject::tr("  Integer: %1").arg(ints.join(QStringLiteral(", ")));
    if (!colors.isEmpty())
        lines << QObject::tr("  Color: %1").arg(colors.join(QStringLiteral(", ")));
    if (!points.isEmpty())
        lines << QObject::tr("  Point3: %1").arg(points.join(QStringLiteral(", ")));
    return lines.join(QLatin1Char('\n'));
}

int selectedVertexCount(const VCGMesh &mesh)
{
    int count = 0;
    for (const auto &v : mesh.vert) {
        if (!v.IsD() && v.IsS())
            ++count;
    }
    return count;
}

// The edges of a polyline and those of a surface, which are bits on its faces.
int selectedEdgeCount(const VCGMesh &mesh)
{
    using Sel = vcg::tri::UpdateSelection<VCGMesh>;
    return int(Sel::EdgeCount(mesh) + Sel::FaceEdgeCount(mesh));
}

// In polygons on a polygon mesh, as its face count is (displayedFaceCount): the framework keeps
// a selection there to whole polygons.
int selectedFaceCount(const Document::MeshEntry &entry)
{
    if (entry.polygonFaceCount >= 0)
        return vcg::tri::Clean<VCGMesh>::CountBitLargePolygons(entry.mesh, true);
    return int(vcg::tri::UpdateSelection<VCGMesh>::FaceCount(entry.mesh));
}

// A count, or nothing for zero: used where a zero would only be noise.
QString countOrBlank(int count)
{
    return count > 0 ? QLocale::system().toString(static_cast<qlonglong>(count)) : QString();
}

int displayedFaceCount(const Document::MeshEntry &entry)
{
    return entry.polygonFaceCount >= 0 ? entry.polygonFaceCount : entry.mesh.FN();
}

bool isIdentityTransform(const QMatrix4x4 &m, float eps = 1e-6f)
{
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            const float expected = (r == c) ? 1.0f : 0.0f;
            if (std::abs(m(r, c) - expected) > eps)
                return false;
        }
    }
    return true;
}

QString meshTransformSummary(const QMatrix4x4 &m)
{
    const QVector3D t(m(0, 3), m(1, 3), m(2, 3));
    const QVector3D cx(m(0, 0), m(1, 0), m(2, 0));
    const QVector3D cy(m(0, 1), m(1, 1), m(2, 1));
    const QVector3D cz(m(0, 2), m(1, 2), m(2, 2));
    const float sx = cx.length();
    const float sy = cy.length();
    const float sz = cz.length();

    // The rotation has to be reported too, and it is the one part the column lengths throw
    // away: a layer turned onto its axes carries no translation and unit scale, so without
    // this it read exactly like a layer with no transform at all.
    QString rotation;
    const bool scalable = (sx > 1e-8f && sy > 1e-8f && sz > 1e-8f);
    if (scalable) {
        const QVector3D ux = cx / sx;
        const QVector3D uy = cy / sy;
        const QVector3D uz = cz / sz;
        // A negative determinant is a mirror, and no axis-and-angle describes one. Say so
        // rather than print the rotation of the flipped frame as if it were the whole story.
        const bool mirrored = QVector3D::dotProduct(QVector3D::crossProduct(ux, uy), uz) < 0.0f;
        QMatrix3x3 basis;
        for (int r = 0; r < 3; ++r) {
            basis(r, 0) = ux[r];
            basis(r, 1) = uy[r];
            basis(r, 2) = mirrored ? -uz[r] : uz[r];
        }
        QVector3D axis;
        float angle = 0.0f;
        QQuaternion::fromRotationMatrix(basis).getAxisAndAngle(&axis, &angle);
        if (angle > 180.0f)
            angle -= 360.0f;
        if (std::abs(angle) > 1e-3f) {
            rotation = QObject::tr("  R(%1° @ %2, %3, %4)")
                           .arg(angle, 0, 'g', 4)
                           .arg(axis.x(), 0, 'g', 3)
                           .arg(axis.y(), 0, 'g', 3)
                           .arg(axis.z(), 0, 'g', 3);
        }
        if (mirrored)
            rotation += QObject::tr("  mirrored");
    }

    return QObject::tr("T(%1, %2, %3)%4  S(%5, %6, %7)")
        .arg(t.x(), 0, 'g', 4)
        .arg(t.y(), 0, 'g', 4)
        .arg(t.z(), 0, 'g', 4)
        .arg(rotation)
        .arg(sx, 0, 'g', 4)
        .arg(sy, 0, 'g', 4)
        .arg(sz, 0, 'g', 4);
}

QString meshTransformTooltip(const QMatrix4x4 &m)
{
    QStringList lines;
    lines << QObject::tr("Mesh transform (4x4):");
    for (int r = 0; r < 4; ++r) {
        lines << QStringLiteral("[ %1  %2  %3  %4 ]")
                     .arg(m(r, 0), 0, 'g', 8)
                     .arg(m(r, 1), 0, 'g', 8)
                     .arg(m(r, 2), 0, 'g', 8)
                     .arg(m(r, 3), 0, 'g', 8);
    }
    return lines.join(QLatin1Char('\n'));
}

QString meshDataSummary(const Document::MeshEntry &entry)
{
    using Mask = vcg::tri::io::Mask;

    QStringList tokens;
    const int mask = entry.ioMask;
    const MeshCustomAttributeInfo attrs = collectCustomAttributes(entry.mesh);
    const bool hasFaces = entry.mesh.FN() > 0;

    if ((mask & Mask::IOM_VERTCOLOR) != 0)
        tokens << QObject::tr("VC");
    if ((mask & Mask::IOM_FACECOLOR) != 0)
        tokens << QObject::tr("FC");
    if ((mask & Mask::IOM_EDGECOLOR) != 0)
        tokens << QObject::tr("EC");
    if ((mask & Mask::IOM_EDGEQUALITY) != 0)
        tokens << QObject::tr("EQ");
    if (hasFaces || (mask & Mask::IOM_VERTNORMAL) != 0)
        tokens << QObject::tr("VN");
    if (hasFaces || (mask & Mask::IOM_FACENORMAL) != 0)
        tokens << QObject::tr("FN");
    if ((mask & Mask::IOM_WEDGNORMAL) != 0)
        tokens << QObject::tr("WN");
    if ((mask & Mask::IOM_VERTTEXCOORD) != 0)
        tokens << QObject::tr("VT");
    if ((mask & Mask::IOM_WEDGTEXCOORD) != 0)
        tokens << QObject::tr("WT");
    if ((mask & Mask::IOM_WEDGTEXMULTI) != 0)
        tokens << QObject::tr("MT");
    if ((mask & Mask::IOM_VERTQUALITY) != 0)
        tokens << QObject::tr("VQ");
    if ((mask & Mask::IOM_FACEQUALITY) != 0)
        tokens << QObject::tr("FQ");
    if (!entry.mesh.vert.empty() && entry.mesh.vert[0].IsCurvatureDirEnabled())
        tokens << QObject::tr("CD");
    if (!entry.mesh.face.empty() && entry.mesh.face.IsCurvatureDirEnabled())
        tokens << QObject::tr("FCD");
    if ((mask & Mask::IOM_EDGEINDEX) != 0 || entry.mesh.EN() > 0)
        tokens << QObject::tr("EI");
    if (attrs.vertexCount() > 0)
        tokens << QObject::tr("VA %1").arg(attrs.vertexCount());
    if (attrs.faceCount() > 0)
        tokens << QObject::tr("FA %1").arg(attrs.faceCount());

    if (!entry.pluginData.empty())
        tokens << QObject::tr("PD %1").arg(entry.pluginData.size());

    const std::vector<LayerTextureInfo> textures = collectLayerTextures(entry);
    if (!textures.empty()) {
        int foundCount = 0;
        for (const LayerTextureInfo &tex : textures) {
            const QString &path = tex.path;
            if (!tex.image.isNull() || QFileInfo::exists(path))
                ++foundCount;
        }
        tokens << QObject::tr("TX %1/%2").arg(foundCount).arg(textures.size());
    }

    if (tokens.isEmpty())
        return QObject::tr("none");
    return tokens.join(QLatin1Char(' '));
}

QString meshDataTooltip(const Document::MeshEntry &entry, int faceCount)
{
    const MeshCustomAttributeInfo attrs = collectCustomAttributes(entry.mesh);
    QStringList lines;
    lines << QObject::tr("Data: %1").arg(meshDataSummary(entry));
    const QString triangleDetail =
        (entry.ioMask & vcg::tri::io::Mask::IOM_BITPOLYGONAL) != 0
            ? QObject::tr(" T=%1").arg(entry.mesh.FN())
            : QString();
    // Only the kinds the layer has: a point cloud is counted in vertices alone.
    QStringList counts{ QObject::tr("V=%1").arg(entry.mesh.VN()) };
    QStringList selected{ QObject::tr("V=%1").arg(selectedVertexCount(entry.mesh)) };
    if (faceCount > 0) {
        counts << QObject::tr("F=%1%2").arg(faceCount).arg(triangleDetail);
        selected << QObject::tr("F=%1").arg(selectedFaceCount(entry));
    }
    if (entry.mesh.EN() > 0) {
        counts << QObject::tr("E=%1").arg(entry.mesh.EN());
    }
    if (const int edges = selectedEdgeCount(entry.mesh); edges > 0 || entry.mesh.EN() > 0)
        selected << QObject::tr("E=%1").arg(edges);
    lines << QObject::tr("Counts: %1").arg(counts.join(QLatin1Char(' ')));
    lines << QObject::tr("Selected: %1").arg(selected.join(QLatin1Char(' ')));
    if (!isIdentityTransform(entry.transform))
        lines << QObject::tr("Transform: %1").arg(meshTransformSummary(entry.transform));
    if (attrs.vertexCount() > 0) {
        lines << QObject::tr("Vertex custom attributes: %1")
                     .arg(ownerAttributeSummary(attrs.vertexInts, attrs.vertexColors, attrs.vertexPoints));
    }
    if (attrs.faceCount() > 0) {
        lines << QObject::tr("Face custom attributes: %1")
                     .arg(ownerAttributeSummary(attrs.faceInts, attrs.faceColors, attrs.facePoints));
    }
    if (!entry.pluginData.empty()) {
        lines << QObject::tr("Plugin data:");
        for (const auto &[ownerKey, data] : entry.pluginData) {
            lines << QObject::tr("  %1: %2")
                         .arg(ownerKey, data ? data->describe() : QObject::tr("(empty)"));
        }
    }
    const std::vector<LayerTextureInfo> textures = collectLayerTextures(entry);
    if (!textures.empty()) {
        lines << QObject::tr("Textures:");
        for (size_t i = 0; i < textures.size(); ++i) {
            const LayerTextureInfo &tex = textures[i];
            const bool exists = !tex.image.isNull()
                || (!tex.path.isEmpty() && QFileInfo::exists(tex.path));
            const QString usage = tex.usage.isEmpty()
                ? QString()
                : QObject::tr(" (%1)").arg(tex.usage.join(QStringLiteral(", ")));
            lines << QObject::tr("  [%1] %2%3 (%4)")
                        .arg(i)
                        .arg(tex.displayName)
                        .arg(usage)
                        .arg(exists ? QObject::tr("found") : QObject::tr("missing"));
        }
    }
    return lines.join(QLatin1Char('\n'));
}

// assetIndex is the position in MeshEntry::textureAssets this ref was built from,
// or -1 when that correspondence is not known (importer-provided material sets).
void appendLayerTexture(
    std::vector<LayerTextureInfo> &out,
    QHash<QString, int> &byKey,
    const MeshIOMaterialTextureRef &ref,
    const QString &usage,
    int assetIndex = -1)
{
    if (!ref.isValid())
        return;

    const QString path = QDir::fromNativeSeparators(ref.filePath.trimmed());
    QString displayName = QFileInfo(ref.fileName.trimmed()).fileName();
    if (displayName.isEmpty())
        displayName = QFileInfo(path).fileName();
    if (displayName.isEmpty())
        displayName = QObject::tr("texture");

    // Identity key: a file path when there is one, else the asset index — keying
    // path-less textures by name would collapse two distinct in-memory textures
    // that happen to share a name into a single row.
    const QString key = !path.isEmpty()
        ? QStringLiteral("path:%1").arg(path.toLower())
        : (assetIndex >= 0 ? QStringLiteral("asset:%1").arg(assetIndex)
                           : QStringLiteral("name:%1").arg(displayName.toLower()));
    const auto it = byKey.constFind(key);
    if (it != byKey.constEnd()) {
        LayerTextureInfo &existing = out[size_t(it.value())];
        if (existing.path.isEmpty() && !path.isEmpty())
            existing.path = path;
        if (existing.assetIndex < 0)
            existing.assetIndex = assetIndex;
        if (!usage.isEmpty() && !existing.usage.contains(usage))
            existing.usage.push_back(usage);
        return;
    }

    LayerTextureInfo info;
    info.displayName = displayName;
    info.path = path;
    info.assetIndex = assetIndex;
    if (!usage.isEmpty())
        info.usage.push_back(usage);
    byKey.insert(key, int(out.size()));
    out.push_back(std::move(info));
}

std::vector<LayerTextureInfo> collectLayerTextures(const Document::MeshEntry &entry)
{
    std::vector<LayerTextureInfo> out;
    QHash<QString, int> byKey;

    if (!entry.materialSet.empty()) {
        for (int slotIndex = 0; slotIndex < int(entry.materialSet.entries.size()); ++slotIndex) {
            const MeshIOMaterialSlot &slot = entry.materialSet.entries[size_t(slotIndex)];
            const QString materialName = slot.name.trimmed();
            const QString prefix = materialName.isEmpty() ? QString() : materialName + QStringLiteral(":");
            forEachTextureRef(slot, [&](MeshIOTextureRole role, const MeshIOMaterialTextureRef &ref) {
                const QString usage = role == MeshIOTextureRole::BaseColor ? QObject::tr("Base")
                    : role == MeshIOTextureRole::Normal                    ? QObject::tr("Normal")
                    : role == MeshIOTextureRole::Occlusion                 ? QObject::tr("AO")
                    : role == MeshIOTextureRole::Roughness                 ? QObject::tr("Rough")
                    : role == MeshIOTextureRole::Metallic                  ? QObject::tr("Metal")
                                                                           : QObject::tr("Emissive");
                appendLayerTexture(out, byKey, ref, prefix + usage, ref.assetIndex);
            });
        }
    }

    if (out.empty()) {
        for (int i = 0; i < entry.textureFilePaths.size(); ++i) {
            MeshIOMaterialTextureRef ref;
            ref.filePath = entry.textureFilePaths.at(i);
            if (i >= 0 && i < entry.textureFileNames.size())
                ref.fileName = entry.textureFileNames.at(i);
            appendLayerTexture(out, byKey, ref, QObject::tr("Base"), i);
        }
    }

    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i].displayName.trimmed().isEmpty())
            out[i].displayName = QObject::tr("texture_%1").arg(int(i));
    }

    // Resolve in-memory images (e.g. dummy textures with no file on disk) so the
    // thumbnail can render them instead of falling back to a placeholder.
    // Resolution order, strongest evidence first:
    //   1. source path  — authoritative whenever the texture is backed by a file;
    //   2. asset index  — the same link the renderer uses (textureAssets[group]),
    //                     and the only dependable one for path-less textures;
    //   3. name         — last resort for importer-built material sets, whose
    //                     slots need not correspond 1:1 to textureAssets.
    // Name matching alone is fragile: displayName is QFileInfo(fileName).fileName(),
    // so any asset name containing a separator, or a slot labelled differently from
    // its asset, silently yields a blank thumbnail and a "missing" size.
    for (LayerTextureInfo &info : out) {
        const MeshIOTextureAsset *match = nullptr;

        if (!info.path.isEmpty()) {
            for (const MeshIOTextureAsset &asset : entry.textureAssets) {
                if (asset.hasImage()
                    && QDir::fromNativeSeparators(asset.sourcePath.trimmed()) == info.path) {
                    match = &asset;
                    break;
                }
            }
        }

        if (!match && info.assetIndex >= 0
            && info.assetIndex < int(entry.textureAssets.size())) {
            const MeshIOTextureAsset &asset = entry.textureAssets[size_t(info.assetIndex)];
            const QString assetPath = QDir::fromNativeSeparators(asset.sourcePath.trimmed());
            // Trust the index only where it cannot contradict a known path.
            if (asset.hasImage()
                && (assetPath.isEmpty() || info.path.isEmpty() || assetPath == info.path))
                match = &asset;
        }

        if (!match && info.path.isEmpty()) {
            for (const MeshIOTextureAsset &asset : entry.textureAssets) {
                if (asset.hasImage() && !asset.name.trimmed().isEmpty()
                    && asset.name.trimmed().compare(info.displayName, Qt::CaseInsensitive) == 0) {
                    match = &asset;
                    break;
                }
            }
        }

        if (match)
            info.image = match->image;
    }
    return out;
}

QString textureDisplaySize(const LayerTextureInfo &texture)
{
    if (!texture.image.isNull())
        return QStringLiteral("%1x%2").arg(texture.image.width()).arg(texture.image.height());

    const QString &path = texture.path;
    if (path.isEmpty() || !QFileInfo::exists(path))
        return QObject::tr("missing");

    QImageReader reader(path);
    const QSize sz = reader.size();
    if (!sz.isValid())
        return QObject::tr("unknown");

    return QStringLiteral("%1x%2").arg(sz.width()).arg(sz.height());
}

QString rasterSizeText(const QSize &size)
{
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0)
        return QObject::tr("unknown");
    return QStringLiteral("%1x%2").arg(size.width()).arg(size.height());
}

QString rasterCameraTypeLabel(CameraShot::CameraType type)
{
    switch (type) {
    case CameraShot::CameraType::Perspective:  return QObject::tr("Perspective");
    case CameraShot::CameraType::Orthographic: return QObject::tr("Orthographic");
    }
    return QObject::tr("Camera");
}

QString rasterCameraSummary(const Document::RasterEntry &entry)
{
    if (!entry.shot.isValid())
        return QObject::tr("—");

    const QVector3D eye = entry.shot.viewPoint();
    return QObject::tr("%1  eye(%2, %3, %4)")
        .arg(rasterCameraTypeLabel(entry.shot.cameraType()))
        .arg(eye.x(), 0, 'g', 4)
        .arg(eye.y(), 0, 'g', 4)
        .arg(eye.z(), 0, 'g', 4);
}

QString rasterCameraTooltip(const Document::RasterEntry &entry)
{
    if (!entry.shot.isValid())
        return QObject::tr("Raster camera: none");

    const QVector3D eye = entry.shot.viewPoint();
    const QVector3D dir = entry.shot.viewDirection();
    const QSize viewport = entry.shot.viewportPx();
    const QVector2D center = entry.shot.centerPx();
    const QVector2D pixelSize = entry.shot.pixelSizeMm();
    QStringList lines;
    lines << QObject::tr("Raster camera: %1").arg(rasterCameraTypeLabel(entry.shot.cameraType()));
    lines << QObject::tr("Viewport: %1").arg(rasterSizeText(viewport));
    lines << QObject::tr("Center: %1, %2 px").arg(center.x(), 0, 'g', 6).arg(center.y(), 0, 'g', 6);
    lines << QObject::tr("Focal: %1").arg(entry.shot.focalMm(), 0, 'g', 6);
    lines << QObject::tr("Pixel size: %1, %2")
                 .arg(pixelSize.x(), 0, 'g', 6)
                 .arg(pixelSize.y(), 0, 'g', 6);
    lines << QObject::tr("Eye: %1, %2, %3")
                 .arg(eye.x(), 0, 'g', 6)
                 .arg(eye.y(), 0, 'g', 6)
                 .arg(eye.z(), 0, 'g', 6);
    lines << QObject::tr("View dir: %1, %2, %3")
                 .arg(dir.x(), 0, 'g', 6)
                 .arg(dir.y(), 0, 'g', 6)
                 .arg(dir.z(), 0, 'g', 6);
    return lines.join(QLatin1Char('\n'));
}

QString rasterPlaneSummary(const RasterPlane &plane)
{
    QString summary = rasterSizeText(plane.size);
    const QString sourcePath = Document::rasterPlaneSourcePath(plane);
    if (!sourcePath.isEmpty())
        summary += QObject::tr("  %1").arg(QFileInfo(sourcePath).fileName());
    return summary;
}

QString rasterDataSummary(const Document::RasterEntry &entry)
{
    QStringList tokens;
    const RasterPlane *plane = entry.currentPlane();
    if (plane)
        tokens << rasterSizeText(plane->size);
    tokens << QObject::tr("PL %1").arg(entry.planes.size());
    if (entry.shot.isValid())
        tokens << QObject::tr("CAM");
    return tokens.join(QLatin1Char(' '));
}

QString rasterDataTooltip(const Document::RasterEntry &entry)
{
    QStringList lines;
    lines << QObject::tr("Raster: %1").arg(entry.name);
    if (!entry.sourcePath.isEmpty())
        lines << QObject::tr("Source: %1").arg(entry.sourcePath);
    lines << QObject::tr("Data: %1").arg(rasterDataSummary(entry));
    lines << QObject::tr("Image revision: %1").arg(entry.imageRevision);
    lines << QObject::tr("Camera revision: %1").arg(entry.cameraRevision);
    lines << rasterCameraTooltip(entry);
    return lines.join(QLatin1Char('\n'));
}

QPixmap textureThumbnail(const QString &path, int w, int h)
{
    w = std::max(8, w);
    h = std::max(8, h);
    const QString cacheKey = QStringLiteral("%1|%2x%3").arg(path).arg(w).arg(h);
    static QHash<QString, QPixmap> cache;
    const auto it = cache.constFind(cacheKey);
    if (it != cache.constEnd())
        return it.value();

    // Check disk cache first
    if (!path.isEmpty() && QFileInfo::exists(path)) {
        const QFileInfo srcInfo(path);
        const QString thumbDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
            + QStringLiteral("/raster_thumbnails");
        const QString hash = QString::fromLatin1(
            QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Md5).toHex());
        const QString cachePath = thumbDir
            + QStringLiteral("/%1_%2x%3.png").arg(hash).arg(w).arg(h);
        if (QFileInfo::exists(cachePath)) {
            const QFileInfo cacheInfo(cachePath);
            if (cacheInfo.lastModified() >= srcInfo.lastModified()) {
                QPixmap cached;
                if (cached.load(cachePath)) {
                    cache.insert(cacheKey, cached);
                    return cached;
                }
            }
        }
    }

    QPixmap out(w, h);
    out.fill(QColor(30, 30, 30));
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);

    bool ok = false;
    QString cachePath;
    if (!path.isEmpty() && QFileInfo::exists(path)) {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const QSize native = reader.size();
        if (native.isValid())
            reader.setScaledSize(native.scaled(w, h, Qt::KeepAspectRatio));
        QImage img = reader.read();
        if (img.isNull()) {
            // Scaled reads are the cheap path and worth keeping, but they only work for
            // formats Qt itself decodes. Anything it declines comes back full size
            // through the fallback and gets scaled below like everything else.
            QString imageError;
            TextureAssociationUtils::readImageFile(path, img, imageError);
        }
        if (!img.isNull()) {
            QImage normalized = img;
            normalized.setDevicePixelRatio(1.0);
            const QImage scaled =
                normalized.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            const QPixmap tex = QPixmap::fromImage(scaled);
            const int x = (w - tex.width()) / 2;
            const int y = (h - tex.height()) / 2;
            p.drawPixmap(x, y, tex);
            ok = true;

            // Persist to disk cache
            const QString thumbDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                + QStringLiteral("/raster_thumbnails");
            const QString hash = QString::fromLatin1(
                QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Md5).toHex());
            cachePath = thumbDir
                + QStringLiteral("/%1_%2x%3.png").arg(hash).arg(w).arg(h);
            QDir().mkpath(thumbDir);
            out.save(cachePath, "PNG");
        }
    }

    if (!ok) {
        p.fillRect(out.rect(), QColor(45, 45, 48));
        p.setPen(QColor(110, 110, 115));
        p.drawLine(2, 2, w - 3, h - 3);
        p.drawLine(2, h - 3, w - 3, 2);
    }

    p.setPen(QColor(95, 95, 100));
    p.drawRect(out.rect().adjusted(0, 0, -1, -1));

    cache.insert(cacheKey, out);
    return out;
}

QPixmap imageThumbnail(const QImage &image, const QString &path, int w, int h)
{
    w = std::max(8, w);
    h = std::max(8, h);
    if (!image.isNull()) {
        QPixmap out(w, h);
        out.fill(QColor(30, 30, 30));
        QPainter p(&out);
        p.setRenderHint(QPainter::Antialiasing, true);
        QImage normalized = image;
        normalized.setDevicePixelRatio(1.0);
        // Smooth (area-averaging) scaling is right for mild downscales, but past a
        // large factor it averages high-frequency content into flat grey — a 512px
        // checkerboard with 8px checks shown at ~54px turns into a uniform square.
        // Nearest-neighbour keeps the pattern recognisable at those ratios.
        const int srcMax = std::max(normalized.width(), normalized.height());
        const bool extremeDownscale = srcMax > 6 * std::max(w, h);
        const QImage scaled = normalized.scaled(
            w, h, Qt::KeepAspectRatio,
            extremeDownscale ? Qt::FastTransformation : Qt::SmoothTransformation);
        const QPixmap px = QPixmap::fromImage(scaled);
        const int x = (w - px.width()) / 2;
        const int y = (h - px.height()) / 2;
        p.drawPixmap(x, y, px);
        p.setPen(QColor(95, 95, 100));
        p.drawRect(out.rect().adjusted(0, 0, -1, -1));
        return out;
    }

    return textureThumbnail(path, w, h);
}

// Hovering a texture or raster thumbnail shows the image at a readable size, with the
// row's tooltip text under it. The tooltip is built on the first hover rather than with
// the row: a panel holding dozens of photos would otherwise decode and encode every one
// of them each time the panel is rebuilt.
class ThumbnailPreview : public QObject
{
public:
    ThumbnailPreview(QLabel *thumb, const QImage &image, const QString &path, const QString &text)
        : QObject(thumb), m_thumb(thumb), m_image(image), m_path(path), m_text(text)
    {
        thumb->installEventFilter(this);
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched != m_thumb || event->type() != QEvent::ToolTip)
            return false;
        if (m_html.isEmpty())
            m_html = buildHtml();
        QToolTip::showText(static_cast<QHelpEvent *>(event)->globalPos(), m_html, m_thumb);
        return true;
    }

private:
    QString buildHtml() const
    {
        constexpr int kSide = 384; // logical pixels, the longer side of the preview
        QSize size = !m_image.isNull() ? m_image.size() : QImageReader(m_path).size();
        if (!size.isValid() || size.isEmpty())
            size = QSize(kSide, kSide);
        size.scale(kSide, kSide, Qt::KeepAspectRatio);
        // Drawn at device resolution and shown at logical size, so it is sharp on HiDPI.
        const qreal dpr = m_thumb->devicePixelRatioF();
        const QPixmap pixmap = imageThumbnail(
            m_image, m_path, int(std::lround(size.width() * dpr)), int(std::lround(size.height() * dpr)));
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        pixmap.save(&buffer, "PNG");
        QString html = QStringLiteral("<img src=\"data:image/png;base64,%1\" width=\"%2\" height=\"%3\">")
                           .arg(QString::fromLatin1(png.toBase64()))
                           .arg(size.width())
                           .arg(size.height());
        if (!m_text.isEmpty())
            html += QStringLiteral("<br>") + m_text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"));
        return html;
    }

    QLabel *m_thumb;
    QImage m_image;
    QString m_path;
    QString m_text;
    QString m_html;
};

QWidget *textureInfoWidget(
    QTreeWidget *owner,
    const LayerTextureInfo &textureInfo,
    Document::StoredState stored,
    const QFontMetrics &fm)
{
    const QString path = textureInfo.path;
    const QString name = textureInfo.displayName;
    const QString size = textureDisplaySize(textureInfo);
    const QString usageText = textureInfo.usage.join(QStringLiteral(", "));
    const int lineH = std::max(8, fm.lineSpacing());
    const int thumbSide = std::max(14, lineH * 2);

    auto *container = new QWidget(owner);
    auto *h = new QHBoxLayout(container);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);

    auto *thumb = new QLabel(container);
    thumb->setFixedSize(thumbSide, thumbSide);
    thumb->setPixmap(imageThumbnail(textureInfo.image, path, thumbSide, thumbSide));

    auto *textCol = new QWidget(container);
    auto *v = new QVBoxLayout(textCol);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto *nameLabel = new QLabel(name, textCol);
    nameLabel->setTextFormat(Qt::PlainText);
    nameLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    nameLabel->setFixedHeight(lineH);

    QString metaLine = size;
    if (!usageText.isEmpty())
        metaLine = QObject::tr("%1  %2").arg(size, usageText);

    auto *sizeLabel = new QLabel(QObject::tr("%1 · %2").arg(storedMark(stored), metaLine), textCol);
    sizeLabel->setTextFormat(Qt::PlainText);
    sizeLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    sizeLabel->setFixedHeight(lineH);

    v->addWidget(nameLabel);
    v->addWidget(sizeLabel);

    h->addWidget(thumb, 0, Qt::AlignVCenter);
    h->addWidget(textCol, 1);

    QString tooltip;
    if (!path.isEmpty())
        tooltip = path;
    if (!textureInfo.usage.isEmpty()) {
        const QString usageLine = QObject::tr("Usage: %1").arg(textureInfo.usage.join(QStringLiteral(", ")));
        tooltip = tooltip.isEmpty() ? usageLine : (tooltip + QLatin1Char('\n') + usageLine);
    }
    if (!tooltip.isEmpty()) {
        container->setToolTip(tooltip);
        nameLabel->setToolTip(tooltip);
        sizeLabel->setToolTip(tooltip);
    }
    new ThumbnailPreview(thumb, textureInfo.image, path, tooltip);

    return container;
}

QWidget *rasterPlaneInfoWidget(
    QTreeWidget *owner,
    const RasterPlane &plane,
    int planeIndex,
    Document::StoredState stored,
    const QFontMetrics &fm)
{
    const QString path = Document::rasterPlaneSourcePath(plane);
    const QString name = Document::rasterPlaneDisplayName(plane, planeIndex);
    const int lineH = std::max(8, fm.lineSpacing());
    const int thumbH = std::max(14, lineH * 2);

    const QSize imgSize = !plane.image.isNull() ? plane.image.size() : plane.size;
    const int thumbW = (imgSize.width() > 0 && imgSize.height() > 0)
        ? std::max(14, int(qreal(thumbH) * imgSize.width() / imgSize.height()))
        : thumbH;

    auto *container = new QWidget(owner);
    auto *h = new QHBoxLayout(container);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);

    auto *thumb = new QLabel(container);
    thumb->setFixedSize(thumbW, thumbH);
    thumb->setPixmap(imageThumbnail(plane.image, path, thumbW, thumbH));

    auto *textCol = new QWidget(container);
    auto *v = new QVBoxLayout(textCol);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto *nameLabel = new QLabel(name, textCol);
    nameLabel->setTextFormat(Qt::PlainText);
    nameLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    nameLabel->setFixedHeight(lineH);

    auto *metaLabel = new QLabel(
        QObject::tr("%1 · %2").arg(storedMark(stored), rasterPlaneSummary(plane)), textCol);
    metaLabel->setTextFormat(Qt::PlainText);
    metaLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    metaLabel->setFixedHeight(lineH);

    v->addWidget(nameLabel);
    v->addWidget(metaLabel);

    h->addWidget(thumb, 0, Qt::AlignVCenter);
    h->addWidget(textCol, 1);

    QStringList tooltipLines;
    tooltipLines << name;
    tooltipLines << rasterPlaneSummary(plane);
    if (!path.isEmpty())
        tooltipLines << path;
    const QString tooltip = tooltipLines.join(QLatin1Char('\n'));
    container->setToolTip(tooltip);
    nameLabel->setToolTip(tooltip);
    metaLabel->setToolTip(tooltip);
    new ThumbnailPreview(thumb, plane.image, path, tooltip);

    return container;
}

QString layerItemKey(int kind, qulonglong id)
{
    if (kind == 0 || id == 0)
        return QString();
    return QStringLiteral("%1:%2").arg(kind).arg(id);
}

QString layerItemKey(QTreeWidgetItem *item)
{
    if (!item)
        return QString();
    QTreeWidgetItem *top = item;
    while (top->parent())
        top = top->parent();

    bool kindOk = false;
    const int kind = top->data(0, kRoleLayerKind).toInt(&kindOk);
    if (!kindOk)
        return QString();

    bool idOk = false;
    const qulonglong id = (kind == kLayerKindRaster)
        ? top->data(0, kRoleRasterId).toULongLong(&idOk)
        : top->data(0, kRoleMeshId).toULongLong(&idOk);
    return idOk ? layerItemKey(kind, id) : QString();
}

// A tree of layers (the meshes, or the rasters), whose rows can be dragged to another place in the list. Qt would
// move the item itself, and "on" another item makes it that item's child, neither of which
// means anything here: the document owns the order, so a drop is turned into a request for
// the document to move the layer and the tree is rebuilt from the result. Only a layer row
// can be dragged -- the rows of attributes under it are not layers -- and dropping on a
// layer's attribute rows counts as dropping on the layer.
class LayerTreeWidget : public QTreeWidget
{
public:
    // `indexRole` is the data role, on a layer row's first column, that holds the layer's position.
    LayerTreeWidget(int indexRole, QWidget *parent) : QTreeWidget(parent), m_indexRole(indexRole)
    {
        setDragEnabled(true);
        setAcceptDrops(true);
        setDropIndicatorShown(true);
        setDragDropMode(QAbstractItemView::InternalMove);
    }

    // Called with the position the layer is moving from and the one it should end up at.
    std::function<void(int from, int to)> moveRequested;

protected:
    void dropEvent(QDropEvent *event) override
    {
        const auto topLevelOf = [](QTreeWidgetItem *item) {
            while (item && item->parent())
                item = item->parent();
            return item;
        };
        const QTreeWidgetItem *dragged = currentItem();
        QTreeWidgetItem *target = topLevelOf(itemAt(event->position().toPoint()));
        bool ok = false;
        const int from = (dragged && !dragged->parent())
            ? dragged->data(0, m_indexRole).toInt(&ok) : -1;
        // Where the drop lands relative to the row it is over: above or below it, or, over its
        // middle, whichever half the pointer is in.
        int insertBefore = topLevelItemCount();
        if (target) {
            const int targetIndex = target->data(0, m_indexRole).toInt();
            const QRect rect = visualItemRect(target);
            const bool above = dropIndicatorPosition() == QAbstractItemView::AboveItem
                || (dropIndicatorPosition() == QAbstractItemView::OnItem
                    && event->position().toPoint().y() < rect.center().y());
            insertBefore = above ? targetIndex : targetIndex + 1;
        }
        event->setDropAction(Qt::IgnoreAction);   // Qt must not move the item itself
        event->accept();
        setState(QAbstractItemView::NoState);
        viewport()->update();
        if (ok && from >= 0 && moveRequested) {
            // The position after the layer has left its old one.
            const int to = insertBefore > from ? insertBefore - 1 : insertBefore;
            if (to != from)
                moveRequested(from, to);
        }
    }

private:
    int m_indexRole;
};

// Numeric sort helper for table columns
class NumericTableItem : public QTableWidgetItem
{
public:
    NumericTableItem(const QString &text, qlonglong value)
        : QTableWidgetItem(text), m_value(value) {}
    bool operator<(const QTableWidgetItem &other) const override
    {
        const auto *o = dynamic_cast<const NumericTableItem *>(&other);
        return o ? m_value < o->m_value : QTableWidgetItem::operator<(other);
    }
private:
    qlonglong m_value;
};
}

// ============================================================================
// LayerWidget implementation
// ============================================================================

// Helper: create the modifier-key eye callback shared by both tree and table views.
static auto makeEyeModifierCallback(Document *doc, int kind) {
    return [doc, kind](const QModelIndex &index, EyeCheckDelegate::EyeAction action) {
        Q_UNUSED(index)
        auto layerCount = [&]() {
            return (kind == kLayerKindRaster) ? doc->rasterCount() : doc->meshCount();
        };
        auto layerVisible = [&](int i) {
            return (kind == kLayerKindRaster) ? doc->raster(i).visible : doc->mesh(i).visible;
        };
        auto applyVisibility = [&](int i, bool v) {
            if (kind == kLayerKindRaster)
                doc->setRasterVisible(i, v);
            else
                doc->setMeshVisible(i, v);
        };

        // Find the self index from the model index's data role
        int selfIdx = -1;
        if (kind == kLayerKindRaster) {
            bool ok = false;
            selfIdx = index.data(kRoleRasterIndex).toInt(&ok);
            if (!ok) selfIdx = -1;
        } else {
            bool ok = false;
            selfIdx = index.data(kRoleMeshIndex).toInt(&ok);
            if (!ok) selfIdx = -1;
        }
        if (selfIdx < 0)
            return;

        switch (action) {
        case EyeCheckDelegate::EyeAction::HideOthers:
            applyVisibility(selfIdx, true);
            for (int i = 0; i < layerCount(); ++i)
                if (i != selfIdx)
                    applyVisibility(i, false);
            break;
        case EyeCheckDelegate::EyeAction::ShowOthers:
            for (int i = 0; i < layerCount(); ++i)
                if (i != selfIdx)
                    applyVisibility(i, true);
            break;
        case EyeCheckDelegate::EyeAction::InvertAll:
            for (int i = 0; i < layerCount(); ++i)
                applyVisibility(i, !layerVisible(i));
            break;
        }
    };
}

LayerWidget::LayerWidget(Document *doc, QWidget *parent)
    : QWidget(parent), m_doc(doc)
{
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    // Stacked widget holding tree (page 0) and table splitter (page 1)
    m_stack = new QStackedWidget(this);
    mainLayout->addWidget(m_stack, 1);

    // The visibility sets: a "+" that keeps what is visible now, and a chip for each set kept,
    // which scrolls sideways when there are more than fit.
    auto *setsBar = new QWidget(this);
    auto *setsLayout = new QHBoxLayout(setsBar);
    setsLayout->setContentsMargins(4, 2, 4, 2);
    setsLayout->setSpacing(4);
    auto *addSet = new QToolButton(setsBar);
    addSet->setText(QStringLiteral("+"));
    addSet->setAutoRaise(true);
    addSet->setToolTip(tr("Keep the layers that are visible now as a visibility set"));
    connect(addSet, &QToolButton::clicked, this, &LayerWidget::saveVisibilitySet);
    setsLayout->addWidget(addSet);
    auto *chipsScroll = new QScrollArea(setsBar);
    chipsScroll->setFrameShape(QFrame::NoFrame);
    chipsScroll->setWidgetResizable(true);
    chipsScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    chipsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto *chipsHost = new QWidget(chipsScroll);
    m_chipsLayout = new QHBoxLayout(chipsHost);
    m_chipsLayout->setContentsMargins(0, 0, 0, 0);
    m_chipsLayout->setSpacing(4);
    m_chipsLayout->addStretch(1);
    chipsScroll->setWidget(chipsHost);
    // As tall as a chip is, which is not known from the host while it holds none: a chip's own size
    // hint, and the scroll bar's too when the style draws one that takes room of its own.
    QToolButton chipProbe;
    chipProbe.setText(QStringLiteral("1 Ag"));
    chipProbe.setAutoRaise(true);
    int chipsHeight = chipProbe.sizeHint().height();
    if (!style()->styleHint(QStyle::SH_ScrollBar_Transient, nullptr, chipsScroll->horizontalScrollBar()))
        chipsHeight += chipsScroll->horizontalScrollBar()->sizeHint().height();
    chipsScroll->setFixedHeight(chipsHeight);
    setsLayout->addWidget(chipsScroll, 1);
    mainLayout->addWidget(setsBar);
    // Alt+1 .. Alt+9 show the first nine sets, whichever widget has the focus.
    for (int i = 0; i < 9; ++i) {
        auto *shortcut = new QShortcut(QKeySequence(Qt::ALT | (Qt::Key_1 + i)), this);
        shortcut->setContext(Qt::ApplicationShortcut);
        connect(shortcut, &QShortcut::activated, this, [this, i] { m_doc->showVisibilitySet(i); });
    }
    connect(m_doc, &Document::visibilitySetsChanged, this, [this] { scheduleRebuild(); });
    // Ctrl+D duplicates the current layer, whichever widget has the focus, as the layer menu shows.
    auto *duplicate = new QShortcut(kDuplicateLayerShortcut, this);
    duplicate->setContext(Qt::ApplicationShortcut);
    connect(duplicate, &QShortcut::activated, this,
            [this] { requestFilterRun(QStringLiteral("duplicate_current_layer"), {}); });

    // --- Tree view (page 0) ---
    auto *treeSplitter = new QSplitter(Qt::Vertical, this);

    auto *meshTree = new LayerTreeWidget(kRoleMeshIndex, this);
    meshTree->moveRequested = [this](int from, int to) { m_doc->moveMesh(from, to); };
    m_meshTree = meshTree;
    m_meshTree->setColumnCount(3);
    m_meshTree->setHeaderHidden(true);
    m_meshTree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_meshTree->header()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_meshTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_meshTree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_meshTree->setColumnWidth(0, kFirstColumnMinWidth);
    auto *meshTreeDelegate = new EyeCheckDelegate(
        makeEyeModifierCallback(doc, kLayerKindMesh), m_meshTree);
    meshTreeDelegate->previewed = [this](const QModelIndex &index) { return isPreviewed(index); };
    m_meshTree->setItemDelegate(meshTreeDelegate);
    treeSplitter->addWidget(m_meshTree);

    connect(m_meshTree, &QTreeWidget::itemChanged, this, &LayerWidget::onTreeItemChanged);
    connect(m_meshTree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
        if (item && item->data(0, kRoleTextureIndex).isValid())
            editTextureName(item);
        else if (item && item->data(0, kRoleScalarName).isValid())
            requestScalarFilterRun(scalarRowRef(item), QStringLiteral("set_current_scalar"));
    });
    connect(m_meshTree, &QTreeWidget::currentItemChanged, this, &LayerWidget::onTreeCurrentItemChanged);

    auto *rasterTree = new LayerTreeWidget(kRoleRasterIndex, this);
    rasterTree->moveRequested = [this](int from, int to) { m_doc->moveRaster(from, to); };
    m_rasterTree = rasterTree;
    m_rasterTree->setColumnCount(3);
    m_rasterTree->setHeaderHidden(true);
    m_rasterTree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_rasterTree->header()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_rasterTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_rasterTree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_rasterTree->setColumnWidth(0, kFirstColumnMinWidth);
    m_rasterTree->setItemDelegate(new EyeCheckDelegate(
        makeEyeModifierCallback(doc, kLayerKindRaster), m_rasterTree));
    treeSplitter->addWidget(m_rasterTree);

    connect(m_rasterTree, &QTreeWidget::itemChanged, this, &LayerWidget::onTreeItemChanged);
    connect(m_rasterTree, &QTreeWidget::currentItemChanged, this, &LayerWidget::onTreeCurrentItemChanged);

    for (QTreeWidget *tree : { m_meshTree, m_rasterTree }) {
        const auto report = [this] {
            if (!m_rebuilding)
                emit expansionChanged(anyLayerExpanded());
        };
        connect(tree, &QTreeWidget::itemExpanded, this, report);
        connect(tree, &QTreeWidget::itemCollapsed, this, report);
    }

    treeSplitter->setStretchFactor(0, 3);
    treeSplitter->setStretchFactor(1, 2);

    m_stack->addWidget(treeSplitter); // page 0

    // --- Table view (page 1) ---
    auto *tableSplitter = new QSplitter(Qt::Vertical, this);
    m_stack->addWidget(tableSplitter); // page 1

    // Mesh table -- columns: Eye(0) | Name(1) | Status(2) | V(3) | E(4) | F(5) | Data(6) | #(7) | ID(8)
    // The last two are off until asked for (see makeColumnsOptional) and sit after Name.
    m_meshTable = new QTableWidget(0, 9, this);
    m_meshTable->setHorizontalHeaderLabels(
        {QString(), tr("Name"), tr("Status"), tr("V"), tr("E"), tr("F"), tr("Data"), tr("#"), tr("ID")});
    m_meshTable->horizontalHeaderItem(7)->setToolTip(
        tr("Position of the layer in the document, counting from 0: the order of the tree view, "
           "and the index a script gives to set_current_mesh. Sort by it to get that order back."));
    m_meshTable->horizontalHeaderItem(8)->setToolTip(
        tr("The layer's id: given when it is created, never reused, and what stays with the "
           "layer when others come and go (a script asks mesh_id_exists for it)."));
    m_meshTable->horizontalHeaderItem(2)->setToolTip(
        tr("Saved: matches its file. Modified: changes have not been saved. "
           "Not saved: no file holds this layer yet."));
    m_meshTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_meshTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_meshTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_meshTable->setColumnWidth(0, 24);
    makeColumnsResizable(m_meshTable, 1);
    makeColumnsOptional(m_meshTable, QStringLiteral("layers/meshTableColumns"),
                        {{2, tr("Status")}, {3, tr("Vertices")}, {4, tr("Edges")}, {5, tr("Faces")},
                         {6, tr("Data")}, {7, tr("Position (#)")}, {8, tr("Id")}},
                        {7, 8}, {7, 8});
    m_meshTable->verticalHeader()->setVisible(false);
    m_meshTable->setSortingEnabled(true);
    m_meshTable->setShowGrid(false);

    auto *meshTableEyeDelegate = new EyeCheckDelegate(
        makeEyeModifierCallback(doc, kLayerKindMesh), m_meshTable);
    meshTableEyeDelegate->previewed = [this](const QModelIndex &index) { return isPreviewed(index); };
    // The whole table, not just the eye column: the preview shades every cell of a row. The other
    // columns hold no check state and paint as they always did.
    m_meshTable->setItemDelegate(meshTableEyeDelegate);

    connect(m_meshTable, &QTableWidget::itemChanged, this, &LayerWidget::onMeshTableCellChanged);
    connect(m_meshTable, &QTableWidget::currentItemChanged, this, &LayerWidget::onMeshTableCurrentItemChanged);

    tableSplitter->addWidget(m_meshTable);

    // Raster table — columns: Eye(0) | Thumb(1) | Name(2) | Size(3) | Planes(4) | Camera(5)
    m_rasterTable = new QTableWidget(0, 8, this);
    m_rasterTable->setHorizontalHeaderLabels(
        {QString(), tr("Thumb"), tr("Name"), tr("Size"), tr("Planes"), tr("Camera"), tr("#"), tr("ID")});
    m_rasterTable->horizontalHeaderItem(6)->setToolTip(
        tr("Position of the raster in the document, counting from 0. Sort by it to get that order back."));
    m_rasterTable->horizontalHeaderItem(7)->setToolTip(
        tr("The raster's id: given when it is created, never reused."));
    m_rasterTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_rasterTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_rasterTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_rasterTable->setColumnWidth(0, 24);
    m_rasterTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_rasterTable->setColumnWidth(1, 56);
    makeColumnsResizable(m_rasterTable, 2);
    makeColumnsOptional(m_rasterTable, QStringLiteral("layers/rasterTableColumns"),
                        {{3, tr("Size")}, {4, tr("Planes")}, {5, tr("Camera")},
                         {6, tr("Position (#)")}, {7, tr("Id")}},
                        {6, 7}, {6, 7});
    m_rasterTable->verticalHeader()->setVisible(false);
    m_rasterTable->verticalHeader()->setDefaultSectionSize(56);
    m_rasterTable->setSortingEnabled(true);
    m_rasterTable->setShowGrid(false);

    auto *rasterTableEyeDelegate = new EyeCheckDelegate(
        makeEyeModifierCallback(doc, kLayerKindRaster), m_rasterTable);
    m_rasterTable->setItemDelegateForColumn(0, rasterTableEyeDelegate);

    connect(m_rasterTable, &QTableWidget::itemChanged, this, &LayerWidget::onRasterTableCellChanged);
    connect(m_rasterTable, &QTableWidget::currentItemChanged, this, &LayerWidget::onRasterTableCurrentItemChanged);

    tableSplitter->addWidget(m_rasterTable);

    // Set initial splitter proportions (60/40)
    tableSplitter->setStretchFactor(0, 3);
    tableSplitter->setStretchFactor(1, 2);

    updateSummary();

    // Document connections — always rebuild
    connect(m_doc, &Document::bulkLoadFinished, this, &LayerWidget::rebuild);
    connect(m_doc, &Document::meshAdded, this, [this](int) {
        scheduleRebuild();
    });
    connect(m_doc, &Document::meshRemoved, this, [this](int) { scheduleRebuild(); });
    connect(m_doc, &Document::meshMoved, this, [this](int, int) { scheduleRebuild(); });
    connect(m_doc, &Document::meshVisibilityChanged, this, [this](int, bool) {
        scheduleRebuild();
    });
    connect(m_doc, &Document::currentMeshChanged, this, [this](int) {
        scheduleRebuild();
    });
    connect(m_doc, &Document::currentLayerChanged, this, [this](CurrentLayerKind, int) {
        scheduleRebuild();
    });
    connect(m_doc, &Document::meshDataChanged, this, [this](int) {
        scheduleRebuild();
    });
    // A selection counts as a change to save, but it must stay cheap: rebuild only when it
    // turns a layer's mark, and otherwise update the selected counts in place. Those cannot
    // wait for a rebuild: a layer that stays Modified, or was never saved, would show the
    // counts of whatever selection it had when it was last rebuilt.
    connect(m_doc, &Document::meshSelectionChanged, this, [this](int index) {
        if (index < 0 || index >= m_doc->meshCount())
            return;
        const auto shown = m_shownStoredStates.constFind(m_doc->mesh(index).meshId);
        if (shown == m_shownStoredStates.constEnd() || shown.value() != int(m_doc->meshStoredState(index)))
            scheduleRebuild();
        else
            refreshSelectionCounts(index);
    });
    connect(m_doc, &Document::rasterAdded, this, [this](int) {
        scheduleRebuild();
    });
    connect(m_doc, &Document::rasterRemoved, this, [this](int) { scheduleRebuild(); });
    connect(m_doc, &Document::rasterMoved, this, [this](int, int) { scheduleRebuild(); });
    connect(m_doc, &Document::rasterVisibilityChanged, this, [this](int, bool) {
        scheduleRebuild();
    });
    connect(m_doc, &Document::currentRasterChanged, this, [this](int) {
        scheduleRebuild();
    });
    connect(m_doc, &Document::rasterDataChanged, this, [this](int) {
        scheduleRebuild();
    });
    // Paths in the tooltips are shown against it.
    connect(m_doc, &Document::directoryChanged, this, &LayerWidget::scheduleRebuild);

    rebuild();
}

void LayerWidget::setViewMode(ViewMode mode)
{
    if (m_viewMode == mode)
        return;
    m_viewMode = mode;
    m_stack->setCurrentIndex(mode == ViewMode::Table ? 1 : 0);
    rebuild();
}

void LayerWidget::toggleViewMode()
{
    setViewMode(m_viewMode == ViewMode::Tree ? ViewMode::Table : ViewMode::Tree);
}

void LayerWidget::scheduleRebuild()
{
    // A project load rebuilds once when it is done; rebuilding per layer, with the tree
    // costing more each time, is what made a 40-mesh project take twice as long to load.
    if (m_rebuildPending || m_doc->isBulkLoading())
        return;
    m_rebuildPending = true;
    QMetaObject::invokeMethod(this, [this]() {
        m_rebuildPending = false;
        rebuild();
    }, Qt::QueuedConnection);
}

// Every other table in every other application lets you drag a column edge, and lets a
// double-click on that edge fit the column to its left. Qt gives both to Interactive
// sections and neither to any other kind -- measured on this Qt: for an Interactive
// section the double-click emits sectionHandleDoubleClicked and Qt itself fits the column
// (40 -> 162 px); for a Fixed one no signal arrives and the width does not move. These
// columns were Fixed, Stretch and ResizeToContents, which is why nothing responded.
//
// So the mode is the fix; the handler below exists to notice that the user has taken an
// interest, not to do the resizing. What ResizeToContents did well was keep a column
// exactly as wide as its contents, and that is worth keeping until they do: the counts
// here run from one digit to eight, and a width chosen while the table was empty would
// clip most documents. Columns therefore track their contents until the user drags or
// double-clicks a handle, and after that they are the user's and nothing moves them again.
// The selected column of one layer's Vert, Edge and Face rows, and the table's tooltip that
// repeats them; the rest of the layer has not changed.
void LayerWidget::refreshSelectionCounts(int meshIndex)
{
    const Document::MeshEntry &entry = m_doc->mesh(meshIndex);
    for (int t = 0; t < m_meshTree->topLevelItemCount(); ++t) {
        QTreeWidgetItem *layer = m_meshTree->topLevelItem(t);
        if (layer->data(0, kRoleMeshId).toULongLong() != qulonglong(entry.meshId))
            continue;
        for (int c = 0; c < layer->childCount(); ++c) {
            QTreeWidgetItem *row = layer->child(c);
            if (row->text(1) == tr("Vert"))
                row->setText(2, countOrBlank(selectedVertexCount(entry.mesh)));
            else if (row->text(1) == tr("Edge")) {
                const int edges = selectedEdgeCount(entry.mesh);
                row->setText(2, countOrBlank(edges));
                row->setHidden(edges == 0 && entry.mesh.EN() == 0);
            }
            else if (row->text(1) == tr("Face"))
                row->setText(2, countOrBlank(selectedFaceCount(entry)));
        }
    }
    if (QTableWidgetItem *name = m_meshTable->item(meshIndex, 1))
        name->setToolTip(meshDataTooltip(entry, displayedFaceCount(entry)));
}

void LayerWidget::makeColumnsResizable(QTableWidget *table, int firstResizable)
{
    QHeaderView *header = table->horizontalHeader();
    for (int column = firstResizable; column < table->columnCount(); ++column)
        header->setSectionResizeMode(column, QHeaderView::Interactive);
    // The last column takes up whatever is left over, so the table has no ragged edge.
    header->setStretchLastSection(true);
    // The style's default minimum is wider than a column of one digit needs, and it is what
    // stops a column being dragged narrower.
    header->setMinimumSectionSize(16);

    connect(header, &QHeaderView::sectionHandleDoubleClicked, this,
            [this, table](int column) {
                m_columnsUserSized = true;
                QSignalBlocker block(table->horizontalHeader());
                table->resizeColumnToContents(column);
            });
    // Qt also resizes sections by itself -- the stretching last one whenever the panel
    // changes size, a first layout -- and none of that is the user taking an interest. It is
    // theirs only when the left button is down over the header, which is how a handle is
    // dragged; counting every resize had the columns settle at Qt's equal default widths
    // and never fit their contents.
    connect(header, &QHeaderView::sectionResized, this, [this, header](int, int, int) {
        if (!m_adjustingColumns && (QApplication::mouseButtons() & Qt::LeftButton)
            && header->viewport()->underMouse())
            m_columnsUserSized = true;
    });
}

// Which columns of a table are shown is the user's: a right-click on the header lists the ones
// that may be hidden, and what they chose is remembered across runs. `optional` pairs each such
// column with the name the menu gives it, `hiddenByDefault` are the ones off until asked for, and
// `placedAfterName` are moved to sit beside the name instead of at the far end, where a column
// added later would otherwise land. Hiding keeps the column's logical index, so nothing that
// reads a cell by column has to know.
void LayerWidget::makeColumnsOptional(
    QTableWidget *table, const QString &settingsKey,
    const QList<QPair<int, QString>> &optional,
    const QList<int> &hiddenByDefault, const QList<int> &placedAfterName)
{
    QHeaderView *header = table->horizontalHeader();
    int visualPosition = 2;   // after the eye and the name
    for (int column : placedAfterName)
        header->moveSection(header->visualIndex(column), visualPosition++);

    const auto toStrings = [](const QList<int> &columns) {
        QStringList list;
        for (int column : columns)
            list << QString::number(column);
        return list;
    };
    QSettings settings;
    const QStringList hidden =
        settings.value(settingsKey, toStrings(hiddenByDefault)).toStringList();
    for (const auto &entry : optional)
        table->setColumnHidden(entry.first, hidden.contains(QString::number(entry.first)));

    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header, &QHeaderView::customContextMenuRequested, this,
            [this, table, header, settingsKey, optional](const QPoint &pos) {
        QMenu menu(table);
        for (const auto &entry : optional) {
            QAction *action = menu.addAction(entry.second);
            action->setCheckable(true);
            action->setChecked(!table->isColumnHidden(entry.first));
            connect(action, &QAction::toggled, table, [this, table, settingsKey, optional,
                                                       column = entry.first](bool shown) {
                table->setColumnHidden(column, !shown);
                if (shown)
                    table->resizeColumnToContents(column);
                QStringList hiddenNow;
                for (const auto &other : optional)
                    if (table->isColumnHidden(other.first))
                        hiddenNow << QString::number(other.first);
                QSettings().setValue(settingsKey, hiddenNow);
            });
        }
        menu.exec(header->mapToGlobal(pos));
    });
}

void LayerWidget::fitColumnsToContents()
{
    if (m_columnsUserSized)
        return;
    m_adjustingColumns = true;
    for (QTableWidget *table : { m_meshTable, m_rasterTable }) {
        if (!table)
            continue;
        QHeaderView *header = table->horizontalHeader();
        for (int column = 0; column < table->columnCount(); ++column) {
            if (header->sectionResizeMode(column) == QHeaderView::Interactive)
                table->resizeColumnToContents(column);
        }
        // A long name is elided rather than allowed to push every number off the panel.
        const int maxNameWidth = qMax(120, int(0.55 * table->viewport()->width()));
        const int nameColumn = (table == m_meshTable) ? 1 : 2;
        if (header->sectionSize(nameColumn) > maxNameWidth)
            table->setColumnWidth(nameColumn, maxNameWidth);
    }
    m_adjustingColumns = false;
}

void LayerWidget::setOpacityAccess(std::function<float(CurrentLayerKind, int)> read,
                                   std::function<void(CurrentLayerKind, int, float)> write)
{
    m_opacityRead = std::move(read);
    m_opacityWrite = std::move(write);
    scheduleRebuild();
}

void LayerWidget::addOpacitySlider(QTreeWidget *tree, QTreeWidgetItem *item, CurrentLayerKind kind,
                                   int index, int rightMargin)
{
    if (!m_opacityRead || !m_opacityWrite)
        return;
    // The item widget covers the whole row, the name and the check mark included, so it paints
    // nothing of its own and leaves every press but the slider's to the tree: a QWidget ignores
    // the mouse events it does not handle, and they go on to its parent, the tree's viewport.
    // It goes on column 1, not 0: Qt makes an item widget the persistent editor of its cell, and
    // QAbstractItemView::edit() then gives that cell's clicks to the editor and never to the
    // delegate, which would leave the check mark dead. A layer row spans its columns, so column
    // 1's rectangle is the whole row too, and every click on the row resolves to column 0.
    auto *row = new QWidget(tree);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, rightMargin, 0);
    layout->addStretch(1);
    auto *slider = new QSlider(Qt::Horizontal, row);
    slider->setObjectName(QStringLiteral("layerOpacity"));
    slider->setRange(0, 100);
    slider->setPageStep(10);
    slider->setFixedWidth(64);
    // Clicking it must not take the keyboard from the tree, whose arrows walk the layers.
    slider->setFocusPolicy(Qt::NoFocus);
    slider->setValue(int(std::lround(m_opacityRead(kind, index) * 100.0f)));
    slider->setToolTip(tr("Opacity of this layer in the active view. Ctrl+wheel in the view sets "
                          "the current layer's."));
    connect(slider, &QSlider::valueChanged, this, [this, kind, index](int value) {
        if (m_opacityWrite)
            m_opacityWrite(kind, index, float(value) / 100.0f);
    });
    layout->addWidget(slider);
    tree->setItemWidget(item, 1, row);
}

void LayerWidget::refreshOpacities()
{
    if (!m_opacityRead)
        return;
    const auto refresh = [this](QTreeWidget *tree, CurrentLayerKind kind, int indexRole) {
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = tree->topLevelItem(i);
            QWidget *row = tree->itemWidget(item, 1);
            auto *slider = row ? row->findChild<QSlider *>(QStringLiteral("layerOpacity")) : nullptr;
            if (!slider)
                continue;
            QSignalBlocker blocker(slider);
            slider->setValue(int(std::lround(m_opacityRead(kind, item->data(0, indexRole).toInt()) * 100.0f)));
        }
    };
    refresh(m_meshTree, CurrentLayerKind::Mesh, kRoleMeshIndex);
    refresh(m_rasterTree, CurrentLayerKind::Raster, kRoleRasterIndex);
}

void LayerWidget::rebuild()
{
    if (m_viewMode == ViewMode::Table)
        rebuildTable();
    else
        rebuildTree();
    updateSummary();
    refreshVisibilitySetChips();
    const auto [shown, total] = layerVisibility();
    emit layerVisibilityChanged(shown, total);
    emit expansionChanged(anyLayerExpanded());
}

void LayerWidget::refreshVisibilitySetChips()
{
    const auto &sets = m_doc->visibilitySets();
    QStringList names;
    for (const Document::VisibilitySet &set : sets)
        names << set.name;

    if (names != m_chipNames) {
        qDeleteAll(m_chips);
        m_chips.clear();
        previewVisibilitySet(-1);   // the chip under the pointer is gone, and no leave will come
        m_chipNames = names;
        for (int i = 0; i < sets.size(); ++i) {
            auto *chip = new QToolButton(m_chipsLayout->parentWidget());
            // The name only: the Alt+number shortcut of the first nine is in the tooltip.
            chip->setText(sets[i].name.size() > 18
                ? sets[i].name.left(17) + QStringLiteral("\u2026") : sets[i].name);
            chip->setCheckable(true);
            chip->setAutoRaise(true);
            chip->setContextMenuPolicy(Qt::CustomContextMenu);
            chip->installEventFilter(this);
            connect(chip, &QToolButton::clicked, this, [this, i] {
                m_doc->showVisibilitySet(i, QApplication::keyboardModifiers() & Qt::ShiftModifier);
            });
            connect(chip, &QToolButton::customContextMenuRequested, this, [this, i, chip](const QPoint &pos) {
                showVisibilitySetMenu(i, chip->mapToGlobal(pos));
            });
            m_chipsLayout->insertWidget(i, chip);
            m_chips.append(chip);
        }
    }
    for (int i = 0; i < m_chips.size(); ++i) {
        QToolButton *chip = m_chips[i];
        QString layers;
        for (std::uint64_t id : sets[i].meshIds) {
            const int index = m_doc->indexOfMeshId(id);
            if (index >= 0)
                layers += (layers.isEmpty() ? QString() : QStringLiteral(", ")) + m_doc->mesh(index).name;
        }
        chip->setToolTip(tr("%1\nShows: %2\nClick to show only these layers, Shift+click to add them to "
                            "the visible ones, right-click for more%3")
                             .arg(sets[i].name, layers.isEmpty() ? tr("(no layer left)") : layers,
                                  i < 9 ? tr(". Alt+%1.").arg(i + 1) : QString()));
        const QSignalBlocker blocker(chip);
        chip->setChecked(m_doc->visibilitySetIsShown(i));
    }
}

int LayerWidget::disclosureArrowCenter() const
{
    // The arrows sit in the indentation that comes before a top-level row.
    return m_meshTree->frameWidth() + m_meshTree->indentation() / 2;
}

int LayerWidget::visibilityCheckCenter() const
{
    // The check mark is where the style puts it in the first column of a top-level row, which
    // begins after that indentation.
    QStyleOptionViewItem option;
    option.initFrom(m_meshTree);
    option.widget = m_meshTree;
    option.features = QStyleOptionViewItem::HasCheckIndicator;
    option.checkState = Qt::Checked;
    option.rect = QRect(0, 0, m_meshTree->columnWidth(0), m_meshTree->fontMetrics().height() + 4);
    const QRect check = style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &option, m_meshTree);
    return m_meshTree->frameWidth() + m_meshTree->indentation() + check.center().x();
}

std::pair<int, int> LayerWidget::layerVisibility() const
{
    int shown = 0;
    for (int i = 0; i < m_doc->meshCount(); ++i)
        shown += m_doc->mesh(i).visible ? 1 : 0;
    for (int i = 0; i < m_doc->rasterCount(); ++i)
        shown += m_doc->raster(i).visible ? 1 : 0;
    return { shown, m_doc->meshCount() + m_doc->rasterCount() };
}

void LayerWidget::toggleAllVisible()
{
    const auto [shown, total] = layerVisibility();
    const bool show = shown < total;
    for (int i = 0; i < m_doc->meshCount(); ++i)
        m_doc->setMeshVisible(i, show);
    for (int i = 0; i < m_doc->rasterCount(); ++i)
        m_doc->setRasterVisible(i, show);
}

QString LayerWidget::askVisibilitySetName()
{
    bool ok = false;
    const QString name = QInputDialog::getText(
        this,
        tr("New Visibility Set"),
        tr("Name:"),
        QLineEdit::Normal,
        tr("Set %1").arg(m_doc->visibilitySets().size() + 1),
        &ok).trimmed();
    return ok ? name : QString();
}

void LayerWidget::saveVisibilitySet()
{
    const QString name = askVisibilitySetName();
    if (!name.isEmpty())
        m_doc->addVisibilitySet(name, m_doc->visibleMeshIds());
}

bool LayerWidget::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave) {
        const int index = m_chips.indexOf(qobject_cast<QToolButton *>(watched));
        if (index >= 0)
            previewVisibilitySet(event->type() == QEvent::Enter ? index : -1);
    }
    return QWidget::eventFilter(watched, event);
}

void LayerWidget::previewVisibilitySet(int index)
{
    const auto &sets = m_doc->visibilitySets();
    const std::vector<std::uint64_t> ids = (index >= 0 && index < int(sets.size()))
        ? sets[index].meshIds : std::vector<std::uint64_t>();
    if (ids == m_previewMeshIds)
        return;
    m_previewMeshIds = ids;
    m_meshTree->viewport()->update();
    m_meshTable->viewport()->update();
}

bool LayerWidget::isPreviewed(const QModelIndex &index) const
{
    if (m_previewMeshIds.empty())
        return false;
    // The layer's index sits on the first cell of its row; the detail rows under it in the tree
    // (vertices, faces, ...) are the layer's too, and are shaded with it.
    QModelIndex row = index;
    while (row.parent().isValid())
        row = row.parent();
    const QVariant stored = row.siblingAtColumn(0).data(kRoleMeshIndex);
    bool ok = false;
    const int meshIndex = stored.toInt(&ok);
    if (!stored.isValid() || !ok || meshIndex < 0 || meshIndex >= m_doc->meshCount())
        return false;
    const std::uint64_t id = m_doc->mesh(meshIndex).meshId;
    return std::find(m_previewMeshIds.begin(), m_previewMeshIds.end(), id) != m_previewMeshIds.end();
}

void LayerWidget::addVisibilitySetActions(QMenu &menu, int meshIndex)
{
    const auto &sets = m_doc->visibilitySets();
    const std::uint64_t id = m_doc->mesh(meshIndex).meshId;
    QMenu *add = menu.addMenu(tr("Add to Visibility Set"));
    QMenu *remove = menu.addMenu(tr("Remove from Visibility Set"));
    for (int i = 0; i < int(sets.size()); ++i) {
        const bool member =
            std::find(sets[i].meshIds.begin(), sets[i].meshIds.end(), id) != sets[i].meshIds.end();
        // '&' would be read as a mnemonic.
        QAction *action = (member ? remove : add)->addAction(QString(sets[i].name).replace(
            QLatin1Char('&'), QStringLiteral("&&")));
        connect(action, &QAction::triggered, this, [this, i, id, member] {
            if (member)
                m_doc->removeFromVisibilitySet(i, { id });
            else
                m_doc->addToVisibilitySet(i, { id });
        });
    }
    add->addSeparator();
    connect(add->addAction(tr("New Set...")), &QAction::triggered, this, [this, id] {
        const QString name = askVisibilitySetName();
        if (!name.isEmpty())
            m_doc->addVisibilitySet(name, { id });
    });
    remove->setEnabled(!remove->isEmpty());
}

void LayerWidget::showVisibilitySetMenu(int index, const QPoint &globalPos)
{
    QMenu menu(this);
    QAction *rename = menu.addAction(tr("Rename..."));
    QAction *update = menu.addAction(tr("Replace with the Visible Layers"));
    menu.addSeparator();
    QAction *remove = menu.addAction(tr("Delete"));
    QAction *chosen = menu.exec(globalPos);
    if (chosen == rename) {
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, tr("Rename Visibility Set"), tr("Name:"), QLineEdit::Normal,
            m_doc->visibilitySets()[index].name, &ok);
        if (ok)
            m_doc->renameVisibilitySet(index, name);
    } else if (chosen == update) {
        m_doc->updateVisibilitySet(index);
    } else if (chosen == remove) {
        m_doc->removeVisibilitySet(index);
    }
}

void LayerWidget::updateSummary()
{
    qlonglong triangles = 0, edges = 0, vertices = 0;
    for (int i = 0; i < m_doc->meshCount(); ++i) {
        const Document::MeshEntry &entry = m_doc->mesh(i);
        triangles += displayedFaceCount(entry);
        edges += entry.mesh.EN();
        vertices += entry.mesh.VN();
    }
    // As in each layer's rows, a kind no layer has is left out rather than shown as zero.
    const QLocale locale = QLocale::system();
    QStringList parts;
    if (triangles > 0)
        parts << tr("%1 T").arg(locale.toString(triangles));
    if (edges > 0)
        parts << tr("%1 E").arg(locale.toString(edges));
    parts << tr("%1 V").arg(locale.toString(vertices));
    m_summaryText = parts.join(QStringLiteral("  "));
    emit summaryChanged(m_summaryText);
}

bool LayerWidget::anyLayerExpanded() const
{
    for (const QTreeWidget *tree : { m_meshTree, m_rasterTree }) {
        for (int row = 0; row < tree->topLevelItemCount(); ++row) {
            if (tree->topLevelItem(row)->isExpanded())
                return true;
        }
    }
    return false;
}

void LayerWidget::toggleExpandAll()
{
    const bool collapse = anyLayerExpanded();
    for (QTreeWidget *tree : { m_meshTree, m_rasterTree }) {
        if (collapse)
            tree->collapseAll();
        else
            tree->expandAll();
    }
    emit expansionChanged(anyLayerExpanded());
}

// ============================================================================
// Tree view
// ============================================================================

void LayerWidget::rebuildTree()
{
    m_rebuilding = true;
    const QLocale locale = QLocale::system();

    // Collect expanded state keys from both trees
    QHash<QString, bool> expandedState;
    const auto collectExpanded = [&](QTreeWidget *tree) {
        for (int row = 0; row < tree->topLevelItemCount(); ++row) {
            QTreeWidgetItem *item = tree->topLevelItem(row);
            if (!item) continue;
            const QString key = layerItemKey(item);
            if (!key.isEmpty())
                expandedState.insert(key, item->isExpanded());
        }
    };
    collectExpanded(m_meshTree);
    collectExpanded(m_rasterTree);
    const QPoint meshScroll = scrollPosition(m_meshTree);
    const QPoint rasterScroll = scrollPosition(m_rasterTree);
    // A layer nobody has opened or closed yet starts expanded, unless there are so many that
    // expanding them all would bury the list (view.collapseLayersAbove).
    const int collapseAbove =
        Preferences::instance().intValue(QStringLiteral("view.collapseLayersAbove"));
    const bool collapseByDefault = m_doc->meshCount() > collapseAbove;

    // --- Rebuild mesh tree ---
    {
        QSignalBlocker b(m_meshTree);
        const QFontMetrics fm(m_meshTree->font());
        int maxCountTextWidth = 0;

        m_meshTree->clear();
        QTreeWidgetItem *meshCurrentItem = nullptr;
        bool currentIsNew = false;

        for (int i = 0; i < m_doc->meshCount(); ++i) {
            const auto &entry = m_doc->mesh(i);
            const int faceCount = displayedFaceCount(entry);
            const MeshCustomAttributeInfo attrs = collectCustomAttributes(entry.mesh);
            const std::vector<LayerTextureInfo> textures = collectLayerTextures(entry);
            const Document::StoredState stored = m_doc->meshStoredState(i);
            m_shownStoredStates[entry.meshId] = int(stored);
            const QString storedLine = storedTip(stored, m_doc->displayPath(entry.sourcePath));
            auto *item = new QTreeWidgetItem(m_meshTree, {entry.name, QString()});
            item->setData(0, Qt::AccessibleDescriptionRole, storedMark(stored));
            const QString itemKey = layerItemKey(kLayerKindMesh, qulonglong(entry.meshId));
            item->setData(0, kRoleLayerKind, kLayerKindMesh);
            item->setData(0, kRoleMeshIndex, i);
            item->setData(0, kRoleMeshId, qulonglong(entry.meshId));
            // Editable: typing a name renames the layer (onTreeItemChanged).
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable
                           | Qt::ItemIsEnabled | Qt::ItemIsEditable);
            item->setCheckState(0, entry.visible ? Qt::Checked : Qt::Unchecked);
            item->setFirstColumnSpanned(true);
            // Left of the stored-state label, which the delegate paints 8 px from the right.
            addOpacitySlider(m_meshTree, item, CurrentLayerKind::Mesh, i, storedMarkWidth(fm) + 16);

            const QString vertCountText = locale.toString(static_cast<qlonglong>(entry.mesh.VN()));
            const QString edgeCountText = countOrBlank(entry.mesh.EN());
            const QString faceCountText = locale.toString(static_cast<qlonglong>(faceCount));
            const QString selectedVertText = countOrBlank(selectedVertexCount(entry.mesh));
            const QString selectedEdgeText = countOrBlank(selectedEdgeCount(entry.mesh));
            const QString selectedFaceText = countOrBlank(selectedFaceCount(entry));
            maxCountTextWidth = std::max(maxCountTextWidth, fm.horizontalAdvance(vertCountText));
            maxCountTextWidth = std::max(maxCountTextWidth, fm.horizontalAdvance(edgeCountText));
            maxCountTextWidth = std::max(maxCountTextWidth, fm.horizontalAdvance(faceCountText));

            auto *vItem = new QTreeWidgetItem({vertCountText, tr("Vert"), selectedVertText});
            vItem->setFlags(vItem->flags() & ~Qt::ItemIsSelectable);
            vItem->setTextAlignment(0, Qt::AlignRight | Qt::AlignVCenter);
            vItem->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
            item->addChild(vItem);
            // A row for each kind the layer has, and Vert always: a point cloud shows one
            // row, a polyline two, a surface Vert and Face. A surface stores no edges to
            // count, so its Edge row shows only while some are selected.
            if (entry.mesh.EN() > 0 || faceCount > 0) {
                auto *eItem = new QTreeWidgetItem({edgeCountText, tr("Edge"), selectedEdgeText});
                eItem->setFlags(eItem->flags() & ~Qt::ItemIsSelectable);
                eItem->setTextAlignment(0, Qt::AlignRight | Qt::AlignVCenter);
                eItem->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
                item->addChild(eItem);
                eItem->setHidden(entry.mesh.EN() == 0 && selectedEdgeText.isEmpty());
            }
            if (faceCount > 0) {
                auto *fItem = new QTreeWidgetItem({faceCountText, tr("Face"), selectedFaceText});
                fItem->setFlags(fItem->flags() & ~Qt::ItemIsSelectable);
                fItem->setTextAlignment(0, Qt::AlignRight | Qt::AlignVCenter);
                fItem->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
                item->addChild(fItem);
            }
            auto *dItem = new QTreeWidgetItem({QString(), tr("Data"), meshDataSummary(entry)});
            dItem->setFlags(dItem->flags() & ~Qt::ItemIsSelectable);
            item->addChild(dItem);

            if (attrs.vertexCount() > 0) {
                auto *vAttrItem = new QTreeWidgetItem(
                    {QString(), tr("VAttr"), ownerAttributeSummary(attrs.vertexInts, attrs.vertexColors, attrs.vertexPoints)});
                vAttrItem->setFlags(vAttrItem->flags() & ~Qt::ItemIsSelectable);
                const QString tip = ownerAttributeTooltip(
                    tr("Vertex"),
                    attrs.vertexInts,
                    attrs.vertexColors,
                    attrs.vertexPoints);
                vAttrItem->setToolTip(0, tip);
                vAttrItem->setToolTip(1, tip);
                vAttrItem->setToolTip(2, tip);
                item->addChild(vAttrItem);
            }

            if (attrs.faceCount() > 0) {
                auto *fAttrItem = new QTreeWidgetItem(
                    {QString(), tr("FAttr"), ownerAttributeSummary(attrs.faceInts, attrs.faceColors, attrs.facePoints)});
                fAttrItem->setFlags(fAttrItem->flags() & ~Qt::ItemIsSelectable);
                const QString tip = ownerAttributeTooltip(
                    tr("Face"),
                    attrs.faceInts,
                    attrs.faceColors,
                    attrs.facePoints);
                fAttrItem->setToolTip(0, tip);
                fAttrItem->setToolTip(1, tip);
                fAttrItem->setToolTip(2, tip);
                item->addChild(fAttrItem);
            }

            // A row per named scalar, the current one of each element first; double-clicking
            // another runs Set Current Scalar, the context menu renames and removes.
            for (const MeshScalars::Element element : MeshScalars::kElements) {
                const QStringList names = MeshScalars::names(entry, element);
                const QString current = MeshScalars::currentName(entry, element);
                const QString label = element == MeshScalars::Element::Face ? tr("FScalar")
                                    : element == MeshScalars::Element::Edge ? tr("EScalar")
                                                                            : tr("VScalar");
                const QString kind = MeshScalars::elementLabel(element);
                for (const QString &name : names) {
                    const bool isCurrent = name == current;
                    auto *sItem = new QTreeWidgetItem(
                        {QString(), label, isCurrent && names.size() > 1 ? tr("%1 (current)").arg(name) : name});
                    sItem->setFlags(sItem->flags() & ~Qt::ItemIsSelectable);
                    sItem->setData(0, kRoleScalarElement, int(element));
                    sItem->setData(0, kRoleScalarName, name);
                    const QString tip = isCurrent
                        ? tr("The current %1 scalar: the one filters, the color map and the histogram read.\n"
                             "Right-click to rename or remove it.").arg(kind)
                        : tr("A %1 scalar that is not current.\n"
                             "Double-click to make it current; right-click to rename or remove it.").arg(kind);
                    for (int column = 0; column < 3; ++column)
                        sItem->setToolTip(column, tip);
                    item->addChild(sItem);
                }
            }

            if (!isIdentityTransform(entry.transform)) {
                auto *xItem = new QTreeWidgetItem(
                    {QString(), tr("Xf"), meshTransformSummary(entry.transform)});
                xItem->setFlags(xItem->flags() & ~Qt::ItemIsSelectable);
                const QString xfTip = meshTransformTooltip(entry.transform);
                xItem->setToolTip(0, xfTip);
                xItem->setToolTip(1, xfTip);
                xItem->setToolTip(2, xfTip);
                item->addChild(xItem);
            }

            for (int texIdx = 0; texIdx < int(textures.size()); ++texIdx) {
                const LayerTextureInfo &tex = textures[size_t(texIdx)];
                const Document::StoredState texStored = m_doc->meshTextureStoredState(i, tex.assetIndex);
                auto *tItem = new QTreeWidgetItem({QString(), tr("Tex %1").arg(texIdx), QString()});
                tItem->setFlags(tItem->flags() & ~Qt::ItemIsSelectable);
                tItem->setData(0, kRoleTextureIndex, tex.assetIndex);
                QString texTip = storedTip(texStored, m_doc->displayPath(tex.path));
                if (!tex.usage.isEmpty()) {
                    const QString usageLine = tr("Usage: %1").arg(tex.usage.join(QStringLiteral(", ")));
                    texTip = texTip.isEmpty() ? usageLine : (texTip + QLatin1Char('\n') + usageLine);
                }
                if (!texTip.isEmpty()) {
                    tItem->setToolTip(0, texTip);
                    tItem->setToolTip(1, texTip);
                    tItem->setToolTip(2, texTip);
                }
                item->addChild(tItem);
                m_meshTree->setItemWidget(tItem, 2, textureInfoWidget(m_meshTree, tex, texStored, fm));
            }

            const QString dataTip = storedLine + QLatin1Char('\n') + meshDataTooltip(entry, faceCount);
            item->setToolTip(0, dataTip);
            item->setToolTip(1, dataTip);
            item->setToolTip(2, dataTip);
            dItem->setToolTip(0, dataTip);
            dItem->setToolTip(1, dataTip);
            dItem->setToolTip(2, dataTip);

            const auto it = expandedState.constFind(itemKey);
            item->setExpanded(it != expandedState.constEnd() ? it.value() : !collapseByDefault);

            if (m_doc->currentLayerKind() == CurrentLayerKind::Mesh
                && i == m_doc->currentMeshIndex()) {
                meshCurrentItem = item;
                currentIsNew = !expandedState.contains(itemKey);
            }
        }

        if (meshCurrentItem)
            m_meshTree->setCurrentItem(meshCurrentItem);
        if (!currentIsNew)
            restoreScrollPosition(m_meshTree, meshScroll);

        const int requiredWidth =
            maxCountTextWidth + kFirstColumnPadding + m_meshTree->indentation() + kFirstColumnTreePadding;
        m_meshTree->setColumnWidth(0, std::max(kFirstColumnMinWidth, requiredWidth));
        m_meshTree->resizeColumnToContents(1);
    }

    // --- Rebuild raster tree ---
    {
        QSignalBlocker b(m_rasterTree);
        const QFontMetrics fm(m_rasterTree->font());

        m_rasterTree->clear();
        QTreeWidgetItem *rasterCurrentItem = nullptr;
        bool currentIsNew = false;

        for (int i = 0; i < m_doc->rasterCount(); ++i) {
            const auto &entry = m_doc->raster(i);
            auto *item = new QTreeWidgetItem(m_rasterTree, {entry.name, QString()});
            const QString itemKey = layerItemKey(kLayerKindRaster, qulonglong(entry.rasterId));
            item->setData(0, kRoleLayerKind, kLayerKindRaster);
            item->setData(0, kRoleRasterIndex, i);
            item->setData(0, kRoleRasterId, qulonglong(entry.rasterId));
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable
                           | Qt::ItemIsEnabled | Qt::ItemIsEditable);
            item->setCheckState(0, entry.visible ? Qt::Checked : Qt::Unchecked);
            item->setFirstColumnSpanned(true);
            // Raster rows have no stored-state label, but keep its room so the sliders of the
            // two trees line up.
            addOpacitySlider(m_rasterTree, item, CurrentLayerKind::Raster, i,
                             storedMarkWidth(m_rasterTree->fontMetrics()) + 16);

            const RasterPlane *currentPlane = entry.currentPlane();
            const QString sizeText = currentPlane ? rasterSizeText(currentPlane->size) : tr("unknown");

            auto *imageItem = new QTreeWidgetItem(
                {sizeText, tr("Image"), currentPlane ? Document::rasterPlaneDisplayName(*currentPlane, entry.currentPlaneIndex) : QString()});
            imageItem->setFlags(imageItem->flags() & ~Qt::ItemIsSelectable);
            imageItem->setTextAlignment(0, Qt::AlignRight | Qt::AlignVCenter);
            item->addChild(imageItem);

            auto *cameraItem = new QTreeWidgetItem({QString(), tr("Camera"), rasterCameraSummary(entry)});
            cameraItem->setFlags(cameraItem->flags() & ~Qt::ItemIsSelectable);
            const QString cameraTip = rasterCameraTooltip(entry);
            cameraItem->setToolTip(0, cameraTip);
            cameraItem->setToolTip(1, cameraTip);
            cameraItem->setToolTip(2, cameraTip);
            item->addChild(cameraItem);

            for (int planeIndex = 0; planeIndex < int(entry.planes.size()); ++planeIndex) {
                const RasterPlane &plane = entry.planes[size_t(planeIndex)];
                const Document::StoredState planeStored = m_doc->rasterPlaneStoredState(i, planeIndex);
                auto *planeItem = new QTreeWidgetItem({QString(), tr("Plane %1").arg(planeIndex), QString()});
                planeItem->setData(0, kRolePlaneIndex, planeIndex);
                planeItem->setFlags((planeItem->flags() | Qt::ItemIsSelectable | Qt::ItemIsEnabled)
                    & ~Qt::ItemIsUserCheckable);
                if (planeIndex == entry.currentPlaneIndex) {
                    QFont pf = planeItem->font(1);
                    pf.setBold(true);
                    planeItem->setFont(1, pf);
                    planeItem->setFont(2, pf);
                }
                const QString planeTip = storedTip(planeStored, m_doc->displayPath(Document::rasterPlaneSourcePath(plane)));
                planeItem->setToolTip(0, planeTip);
                planeItem->setToolTip(1, planeTip);
                planeItem->setToolTip(2, planeTip);
                item->addChild(planeItem);
                m_rasterTree->setItemWidget(planeItem, 2, rasterPlaneInfoWidget(m_rasterTree, plane, planeIndex, planeStored, fm));
            }

            const QString dataTip = rasterDataTooltip(entry);
            item->setToolTip(0, dataTip);
            item->setToolTip(1, dataTip);
            item->setToolTip(2, dataTip);
            imageItem->setToolTip(0, dataTip);
            imageItem->setToolTip(1, dataTip);
            imageItem->setToolTip(2, dataTip);

            const auto it = expandedState.constFind(itemKey);
            item->setExpanded(it != expandedState.constEnd() ? it.value()
                                                              : m_doc->rasterCount() <= collapseAbove);

            if (m_doc->currentLayerKind() == CurrentLayerKind::Raster
                && i == m_doc->currentRasterIndex()) {
                rasterCurrentItem = item;
                currentIsNew = !expandedState.contains(itemKey);
            }
        }

        if (rasterCurrentItem)
            m_rasterTree->setCurrentItem(rasterCurrentItem);
        if (!currentIsNew)
            restoreScrollPosition(m_rasterTree, rasterScroll);

        m_rasterTree->setVisible(m_doc->rasterCount() > 0);
    }

    updateCurrentItemVisuals();
    m_rebuilding = false;
}

// ============================================================================
// Table view
// ============================================================================

void LayerWidget::rebuildTable()
{
    m_rebuilding = true;
    const QLocale locale = QLocale::system();
    const auto rowForLayer = [](QTableWidget *table, int role, int layerIndex) {
        for (int row = 0; row < table->rowCount(); ++row) {
            QTableWidgetItem *item = table->item(row, 0);
            if (item && item->data(role).toInt() == layerIndex)
                return row;
        }
        return -1;
    };

    // --- Mesh table ---
    {
        QSignalBlocker meshBlocker(m_meshTable);

        m_meshTable->setSortingEnabled(false);
        m_meshTable->setRowCount(m_doc->meshCount());

        for (int i = 0; i < m_doc->meshCount(); ++i) {
            const auto &entry = m_doc->mesh(i);
            const int faceCount = displayedFaceCount(entry);

            // Eye column (0) — always read from document state
            auto *eyeItem = new QTableWidgetItem();
            eyeItem->setFlags(eyeItem->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
            eyeItem->setData(kRoleMeshIndex, i);
            eyeItem->setCheckState(entry.visible ? Qt::Checked : Qt::Unchecked);
            m_meshTable->setItem(i, 0, eyeItem);

            // Name column (1): the label as it is; where the layer comes from has a column of
            // its own.
            auto *nameItem = new QTableWidgetItem(entry.name);
            nameItem->setData(kRoleMeshIndex, i);
            nameItem->setFlags(nameItem->flags() | Qt::ItemIsSelectable | Qt::ItemIsEnabled);
            nameItem->setToolTip(meshDataTooltip(entry, faceCount));
            m_meshTable->setItem(i, 1, nameItem);

            // Status column (2): whether its file holds it (storedMark)
            const Document::StoredState stored = m_doc->meshStoredState(i);
            m_shownStoredStates[entry.meshId] = int(stored);
            auto *provenanceItem = new QTableWidgetItem(storedMark(stored));
            provenanceItem->setFlags(provenanceItem->flags() & ~Qt::ItemIsEditable);
            provenanceItem->setTextAlignment(Qt::AlignCenter);
            provenanceItem->setToolTip(storedTip(stored, m_doc->displayPath(entry.sourcePath)));
            m_meshTable->setItem(i, 2, provenanceItem);

            // V column (3)
            auto *vItem = new NumericTableItem(
                locale.toString(static_cast<qlonglong>(entry.mesh.VN())),
                static_cast<qlonglong>(entry.mesh.VN()));
            vItem->setFlags(vItem->flags() & ~Qt::ItemIsEditable);
            vItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_meshTable->setItem(i, 3, vItem);

            // E column (4). E and F are left blank for a layer without that kind, as the
            // tree leaves out the row; the value still sorts as zero.
            auto *eItem = new NumericTableItem(
                countOrBlank(entry.mesh.EN()),
                static_cast<qlonglong>(entry.mesh.EN()));
            eItem->setFlags(eItem->flags() & ~Qt::ItemIsEditable);
            eItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_meshTable->setItem(i, 4, eItem);

            // F column (5)
            auto *fItem = new NumericTableItem(
                countOrBlank(faceCount),
                static_cast<qlonglong>(faceCount));
            fItem->setFlags(fItem->flags() & ~Qt::ItemIsEditable);
            fItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_meshTable->setItem(i, 5, fItem);

            // Data column (6)
            auto *dItem = new QTableWidgetItem(meshDataSummary(entry));
            dItem->setFlags(dItem->flags() & ~Qt::ItemIsEditable);
            m_meshTable->setItem(i, 6, dItem);

            // # and ID columns (7, 8)
            const auto numberItem = [](qlonglong value) {
                auto *item = new NumericTableItem(QString::number(value), value);
                item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                return item;
            };
            m_meshTable->setItem(i, 7, numberItem(i));
            m_meshTable->setItem(i, 8, numberItem(qlonglong(entry.meshId)));
        }

        m_meshTable->setSortingEnabled(true);

        const int currentMeshRow =
            rowForLayer(m_meshTable, kRoleMeshIndex, m_doc->currentMeshIndex());
        if (m_doc->currentLayerKind() == CurrentLayerKind::Mesh && currentMeshRow >= 0)
            m_meshTable->selectRow(currentMeshRow);
        else
            m_meshTable->clearSelection();
    }

    // --- Raster table ---
    {
        QSignalBlocker rasterBlocker(m_rasterTable);

        m_rasterTable->setSortingEnabled(false);
        m_rasterTable->setRowCount(m_doc->rasterCount());

        for (int i = 0; i < m_doc->rasterCount(); ++i) {
            const auto &entry = m_doc->raster(i);

            // Eye column (0) — always read from document state
            auto *eyeItem = new QTableWidgetItem();
            eyeItem->setFlags(eyeItem->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
            eyeItem->setData(kRoleRasterIndex, i);
            eyeItem->setCheckState(entry.visible ? Qt::Checked : Qt::Unchecked);
            m_rasterTable->setItem(i, 0, eyeItem);

            // Thumb column (1)
            const RasterPlane *plane = entry.currentPlane();
            const QString sourcePath = plane ? Document::rasterPlaneSourcePath(*plane) : QString();
            const QImage planeImg = plane ? plane->image : QImage();
            auto *thumbLabel = new QLabel();
            thumbLabel->setFixedSize(54, 54);
            thumbLabel->setAlignment(Qt::AlignCenter);
            thumbLabel->setPixmap(imageThumbnail(planeImg, sourcePath, 54, 54));
            if (plane)
                new ThumbnailPreview(thumbLabel, planeImg, sourcePath, entry.name);
            m_rasterTable->setCellWidget(i, 1, thumbLabel);

            // Name column (2)
            auto *nameItem = new QTableWidgetItem(entry.name);
            nameItem->setData(kRoleRasterIndex, i);
            nameItem->setFlags(nameItem->flags() | Qt::ItemIsSelectable | Qt::ItemIsEnabled);
            nameItem->setToolTip(rasterDataTooltip(entry));
            m_rasterTable->setItem(i, 2, nameItem);

            // Size column (3)
            QString sizeStr = plane ? rasterSizeText(plane->size) : tr("—");
            auto *sizeItem = new QTableWidgetItem(sizeStr);
            sizeItem->setFlags(sizeItem->flags() & ~Qt::ItemIsEditable);
            sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_rasterTable->setItem(i, 3, sizeItem);

            // Planes column (4)
            auto *planesItem = new NumericTableItem(
                locale.toString(static_cast<qlonglong>(entry.planes.size())),
                static_cast<qlonglong>(entry.planes.size()));
            planesItem->setFlags(planesItem->flags() & ~Qt::ItemIsEditable);
            planesItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_rasterTable->setItem(i, 4, planesItem);

            // Camera column (5)
            QString camStr = entry.shot.isValid()
                ? rasterCameraTypeLabel(entry.shot.cameraType())
                : tr("—");
            auto *camItem = new QTableWidgetItem(camStr);
            camItem->setFlags(camItem->flags() & ~Qt::ItemIsEditable);
            camItem->setToolTip(rasterCameraTooltip(entry));
            m_rasterTable->setItem(i, 5, camItem);

            // # and ID columns (6, 7)
            const auto numberItem = [](qlonglong value) {
                auto *item = new NumericTableItem(QString::number(value), value);
                item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                return item;
            };
            m_rasterTable->setItem(i, 6, numberItem(i));
            m_rasterTable->setItem(i, 7, numberItem(qlonglong(entry.rasterId)));
        }

        m_rasterTable->setSortingEnabled(true);
        m_rasterTable->setVisible(m_doc->rasterCount() > 0);

        const int currentRasterRow =
            rowForLayer(m_rasterTable, kRoleRasterIndex, m_doc->currentRasterIndex());
        if (m_doc->currentLayerKind() == CurrentLayerKind::Raster && currentRasterRow >= 0)
            m_rasterTable->selectRow(currentRasterRow);
        else
            m_rasterTable->clearSelection();
    }

    fitColumnsToContents();
    m_rebuilding = false;
}

// ============================================================================
// Tree slots
// ============================================================================

void LayerWidget::onTreeItemChanged(QTreeWidgetItem *item, int column)
{
    if (m_rebuilding || !item || column != 0)
        return;
    if (item->parent())
        return;

    const LayerItemRef ref = layerRefForItem(item);
    if (ref.index < 0)
        return;

    // The name and the eye share the column: a text that is not the layer's name is a rename.
    const QString name = ref.kind == LayerItemKind::Mesh ? m_doc->mesh(ref.index).name
                                                         : m_doc->raster(ref.index).name;
    if (item->text(0) != name) {
        renameLayer(ref, item->text(0));
        return;
    }
    const bool visible = (item->checkState(0) == Qt::Checked);
    if (ref.kind == LayerItemKind::Mesh)
        m_doc->setMeshVisible(ref.index, visible);
    else if (ref.kind == LayerItemKind::Raster)
        m_doc->setRasterVisible(ref.index, visible);
}

void LayerWidget::onTreeCurrentItemChanged(QTreeWidgetItem *current, QTreeWidgetItem *)
{
    if (m_rebuilding)
        return;

    // Check if the clicked item is a plane sub-item
    if (current && current->parent()) {
        bool planeOk = false;
        const int planeIndex = current->data(0, kRolePlaneIndex).toInt(&planeOk);
        if (planeOk) {
            const LayerItemRef ref = layerRefForItem(current);
            if (ref.kind == LayerItemKind::Raster && ref.index >= 0) {
                m_doc->setCurrentRasterIndex(ref.index);
                m_doc->setCurrentRasterPlaneIndex(ref.index, planeIndex);
                updateCurrentItemVisuals();
                return;
            }
        }
    }

    const LayerItemRef ref = layerRefForItem(current);
    if (ref.kind == LayerItemKind::Mesh && ref.index >= 0)
        m_doc->setCurrentMeshIndex(ref.index);
    else if (ref.kind == LayerItemKind::Raster && ref.index >= 0)
        m_doc->setCurrentRasterIndex(ref.index);

    updateCurrentItemVisuals();
}

// ============================================================================
// Table slots
// ============================================================================

void LayerWidget::onMeshTableCellChanged(QTableWidgetItem *item)
{
    if (m_rebuilding || !item)
        return;
    // The eye (0) is checkable and the name (1) is editable; nothing else changes by hand.
    if (item->column() != 0 && item->column() != 1)
        return;

    bool ok = false;
    const int index = item->data(kRoleMeshIndex).toInt(&ok);
    if (!ok || index < 0 || index >= m_doc->meshCount())
        return;

    if (item->column() == 0) {
        const bool visible = (item->checkState() == Qt::Checked);
        m_doc->setMeshVisible(index, visible);
        return;
    }

    renameLayer({ LayerItemKind::Mesh, index }, item->text());
}

void LayerWidget::onRasterTableCellChanged(QTableWidgetItem *item)
{
    if (m_rebuilding || !item)
        return;
    // The eye (0) is checkable and the name (2) is editable; nothing else changes by hand.
    if (item->column() != 0 && item->column() != 2)
        return;

    bool ok = false;
    const int index = item->data(kRoleRasterIndex).toInt(&ok);
    if (!ok || index < 0 || index >= m_doc->rasterCount())
        return;

    if (item->column() == 2) {
        renameLayer({ LayerItemKind::Raster, index }, item->text());
        return;
    }
    const bool visible = (item->checkState() == Qt::Checked);
    m_doc->setRasterVisible(index, visible);
}

void LayerWidget::requestFilterRun(const QString &filterId, const QVariantMap &parameters)
{
    for (const Document::FilterInfo &info : m_doc->filterInfos()) {
        if (info.descriptor.id == filterId) {
            emit filterRunRequested(info.key, info.descriptor.name, parameters);
            return;
        }
    }
    scheduleRebuild(); // no such filter in this build: put the old name back
}

LayerWidget::ScalarRowRef LayerWidget::scalarRowRef(QTreeWidgetItem *scalarItem)
{
    const LayerItemRef ref = layerRefForItem(scalarItem);
    return { ref.kind == LayerItemKind::Mesh ? ref.index : -1,
             scalarItem->data(0, kRoleScalarElement).toInt(),
             scalarItem->data(0, kRoleScalarName).toString() };
}

void LayerWidget::requestScalarFilterRun(const ScalarRowRef &scalar, const QString &filterId,
                                         QVariantMap parameters)
{
    if (scalar.meshIndex < 0 || scalar.meshIndex >= m_doc->meshCount())
        return;
    // The scalar filters act on the current layer.
    m_doc->setCurrentMeshIndex(scalar.meshIndex);
    parameters.insert(QStringLiteral("element"), MeshScalars::elementKey(MeshScalars::Element(scalar.element)));
    parameters.insert(QStringLiteral("name"), scalar.name);
    requestFilterRun(filterId, parameters);
}

void LayerWidget::renameLayer(LayerItemRef ref, const QString &typedName)
{
    const QString newName = typedName.trimmed();
    const bool isMesh = ref.kind == LayerItemKind::Mesh;
    const QString oldName = isMesh ? m_doc->mesh(ref.index).name : m_doc->raster(ref.index).name;
    if (newName.isEmpty() || newName == oldName) {
        scheduleRebuild();
        return;
    }
    // The rename filters act on the current layer.
    if (isMesh)
        m_doc->setCurrentMeshIndex(ref.index);
    else
        m_doc->setCurrentRasterIndex(ref.index);
    requestFilterRun(isMesh ? QStringLiteral("rename_current_mesh_layer")
                            : QStringLiteral("rename_current_raster"),
                     QVariantMap{ { QStringLiteral("newName"), newName } });
}

void LayerWidget::editTextureName(QTreeWidgetItem *textureItem)
{
    bool ok = false;
    const int assetIndex = textureItem->data(0, kRoleTextureIndex).toInt(&ok);
    const LayerItemRef ref = layerRefForItem(textureItem->parent());
    // A texture with no asset of its own (assetIndex -1) is not one Rename Texture can reach.
    if (!ok || assetIndex < 0 || ref.kind != LayerItemKind::Mesh || ref.index < 0)
        return;

    const int meshIndex = ref.index;
    const QString oldName =
        Document::meshTextureDisplayName(m_doc->mesh(meshIndex), assetIndex);
    auto *edit = new QLineEdit(oldName, m_meshTree);
    edit->selectAll();
    // The thumbnail and its details come back with the rebuild either way.
    m_meshTree->setItemWidget(textureItem, 2, edit);
    edit->setFocus();
    auto finish = [this, edit, meshIndex, assetIndex, oldName](bool apply) {
        // editingFinished also comes when the focus leaves; act once.
        if (edit->property("finished").toBool())
            return;
        edit->setProperty("finished", true);
        const QString newName = edit->text().trimmed();
        if (!apply || newName.isEmpty() || newName == oldName
            || meshIndex >= m_doc->meshCount()) {
            scheduleRebuild();
            return;
        }
        m_doc->setCurrentMeshIndex(meshIndex);
        // The filter numbers textures from 1, as the texture list shows them.
        requestFilterRun(QStringLiteral("rename_texture"),
                         QVariantMap{ { QStringLiteral("texture"), assetIndex + 1 },
                                      { QStringLiteral("textureName"), newName } });
    };
    connect(edit, &QLineEdit::editingFinished, this, [finish] { finish(true); });
    auto *cancel = new QShortcut(QKeySequence::Cancel, edit);
    cancel->setContext(Qt::WidgetShortcut);
    connect(cancel, &QShortcut::activated, this, [finish] { finish(false); });
}

void LayerWidget::onMeshTableCurrentItemChanged(QTableWidgetItem *current, QTableWidgetItem *)
{
    if (m_rebuilding || !current)
        return;

    // Get the name column item for this row (column 1 has kRoleMeshIndex)
    QTableWidgetItem *nameItem = m_meshTable->item(current->row(), 1);
    if (!nameItem)
        return;

    bool ok = false;
    const int index = nameItem->data(kRoleMeshIndex).toInt(&ok);
    if (ok && index >= 0 && index < m_doc->meshCount())
        m_doc->setCurrentMeshIndex(index);
}

void LayerWidget::onRasterTableCurrentItemChanged(QTableWidgetItem *current, QTableWidgetItem *)
{
    if (m_rebuilding || !current)
        return;

    QTableWidgetItem *nameItem = m_rasterTable->item(current->row(), 2);
    if (!nameItem)
        return;

    bool ok = false;
    const int index = nameItem->data(kRoleRasterIndex).toInt(&ok);
    if (ok && index >= 0 && index < m_doc->rasterCount())
        m_doc->setCurrentRasterIndex(index);
}

// ============================================================================
// Shared helpers
// ============================================================================

LayerWidget::LayerItemRef LayerWidget::layerRefForItem(QTreeWidgetItem *item) const
{
    if (!item)
        return {};

    QTreeWidgetItem *top = item;
    while (top->parent())
        top = top->parent();

    bool ok = false;
    const int kind = top->data(0, kRoleLayerKind).toInt(&ok);
    if (!ok)
        return {};
    if (kind == kLayerKindMesh) {
        const int idx = top->data(0, kRoleMeshIndex).toInt(&ok);
        return ok ? LayerItemRef{LayerItemKind::Mesh, idx} : LayerItemRef{};
    }
    if (kind == kLayerKindRaster) {
        const int idx = top->data(0, kRoleRasterIndex).toInt(&ok);
        return ok ? LayerItemRef{LayerItemKind::Raster, idx} : LayerItemRef{};
    }
    return {};
}

void LayerWidget::updateCurrentItemVisuals()
{
    const int currentMeshIdx = m_doc->currentMeshIndex();
    const int currentRasterIdx = m_doc->currentRasterIndex();
    const auto setBold = [](QTreeWidgetItem *item, bool bold) {
        QFont f0 = item->font(0), f1 = item->font(1), f2 = item->font(2);
        f0.setBold(bold); f1.setBold(bold); f2.setBold(bold);
        item->setFont(0, f0); item->setFont(1, f1); item->setFont(2, f2);
    };
    for (int i = 0; i < m_meshTree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_meshTree->topLevelItem(i);
        const LayerItemRef ref = layerRefForItem(item);
        const bool isCurrent = ref.kind == LayerItemKind::Mesh && currentMeshIdx >= 0 && ref.index == currentMeshIdx;
        setBold(item, isCurrent);
    }
    for (int i = 0; i < m_rasterTree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_rasterTree->topLevelItem(i);
        const LayerItemRef ref = layerRefForItem(item);
        const bool isCurrent = ref.kind == LayerItemKind::Raster && currentRasterIdx >= 0 && ref.index == currentRasterIdx;
        setBold(item, isCurrent);
    }
}

namespace {
// Every format the installed image plugins can write, PNG first; the suffix picks one.
QString imageSaveFilter()
{
    QStringList patterns;
    for (const QByteArray &format : QImageWriter::supportedImageFormats())
        patterns << QStringLiteral("*.") + QString::fromLatin1(format);
    patterns.removeDuplicates();
    return QObject::tr("PNG Image (*.png);;Images (%1);;All Files (*)").arg(patterns.join(QLatin1Char(' ')));
}
}

void LayerWidget::savePlaneImage(int rasterIndex, int planeIndex)
{
    if (rasterIndex < 0 || rasterIndex >= m_doc->rasterCount())
        return;
    const Document::RasterEntry &entry = m_doc->raster(rasterIndex);
    if (planeIndex < 0 || planeIndex >= int(entry.planes.size()))
        return;
    const RasterPlane &plane = entry.planes[size_t(planeIndex)];
    const QString defaultName = Document::rasterPlaneDisplayName(plane, planeIndex);
    const QString path = QFileDialog::getSaveFileName(
        this,
        tr("Save Plane Image"),
        FileDialogDirectory::startingPath(QStringLiteral("raster"), defaultName),
        imageSaveFilter());
    if (path.isEmpty())
        return;
    FileDialogDirectory::remember(QStringLiteral("raster"), path);
    QString error;
    if (!m_doc->saveRasterPlaneImage(rasterIndex, planeIndex, path, &error))
        QMessageBox::critical(this, tr("Save Plane Image"), error);
}

void LayerWidget::saveMeshTexture(int meshIndex, int textureIndex)
{
    if (meshIndex < 0 || meshIndex >= m_doc->meshCount())
        return;
    const Document::MeshEntry &entry = m_doc->mesh(meshIndex);
    QString defaultName = QFileInfo(Document::meshTextureSourcePath(entry, textureIndex)).fileName();
    if (defaultName.isEmpty())
        defaultName = Document::meshTextureDisplayName(entry, textureIndex);
    if (QFileInfo(defaultName).suffix().isEmpty())
        defaultName += QStringLiteral(".png");
    const QString path = QFileDialog::getSaveFileName(
        this,
        tr("Save Texture"),
        FileDialogDirectory::startingPath(QStringLiteral("texture"), defaultName),
        imageSaveFilter());
    if (path.isEmpty())
        return;
    FileDialogDirectory::remember(QStringLiteral("texture"), path);
    QString error;
    if (!m_doc->saveMeshTexture(meshIndex, textureIndex, path, &error))
        QMessageBox::critical(this, tr("Save Texture"), error);
}

LayerWidget::LayerItemRef LayerWidget::layerRefAt(const QPoint &widgetPos) const
{
    const auto localPos = [this, &widgetPos](const QAbstractScrollArea *view) {
        return view->viewport()->mapFrom(this, widgetPos);
    };
    const auto isUnder = [&](const QAbstractScrollArea *view) {
        return view && view->isVisible()
            && view->viewport()->rect().contains(localPos(view));
    };

    if (m_viewMode == ViewMode::Tree) {
        if (isUnder(m_meshTree))
            return layerRefForItem(m_meshTree->itemAt(localPos(m_meshTree)));
        if (isUnder(m_rasterTree))
            return layerRefForItem(m_rasterTree->itemAt(localPos(m_rasterTree)));
        return {};
    }

    // Both tables can be sorted by any column, so a row number is not a layer number. The
    // layer index travels with the row, in the eye column's role data.
    const auto indexInRow = [](const QTableWidget *table, int row, int role) {
        const QTableWidgetItem *item = table->item(row, 0);
        if (!item)
            return -1;
        bool ok = false;
        const int index = item->data(role).toInt(&ok);
        return ok ? index : -1;
    };

    if (isUnder(m_meshTable)) {
        const int row = m_meshTable->rowAt(localPos(m_meshTable).y());
        const int index = (row >= 0) ? indexInRow(m_meshTable, row, kRoleMeshIndex) : -1;
        if (index >= 0 && index < m_doc->meshCount())
            return LayerItemRef { LayerItemKind::Mesh, index };
    }
    if (isUnder(m_rasterTable)) {
        const int row = m_rasterTable->rowAt(localPos(m_rasterTable).y());
        const int index = (row >= 0) ? indexInRow(m_rasterTable, row, kRoleRasterIndex) : -1;
        if (index >= 0 && index < m_doc->rasterCount())
            return LayerItemRef { LayerItemKind::Raster, index };
    }
    return {};
}

void LayerWidget::contextMenuEvent(QContextMenuEvent *event)
{
    // A raster's planes are children of its row, so they exist only in the tree. Everything
    // below this block works in either view.
    QTreeWidgetItem *itemUnderCursor = nullptr;
    if (m_viewMode == ViewMode::Tree) {
        const QPoint meshPos = m_meshTree->viewport()->mapFrom(this, event->pos());
        const QPoint rasterPos = m_rasterTree->viewport()->mapFrom(this, event->pos());
        if (m_meshTree->viewport()->rect().contains(meshPos))
            itemUnderCursor = m_meshTree->itemAt(meshPos);
        else if (m_rasterTree->viewport()->rect().contains(rasterPos))
            itemUnderCursor = m_rasterTree->itemAt(rasterPos);
    }

    // Right-click on a texture child item
    if (itemUnderCursor && itemUnderCursor->parent()) {
        bool textureOk = false;
        const int textureIndex = itemUnderCursor->data(0, kRoleTextureIndex).toInt(&textureOk);
        const LayerItemRef ref = layerRefForItem(itemUnderCursor);
        if (textureOk && ref.kind == LayerItemKind::Mesh && ref.index >= 0 && ref.index < m_doc->meshCount()) {
            // A texture with no asset of its own (index -1) is not one the texture filters reach.
            const bool hasAsset = textureIndex >= 0
                && textureIndex < int(m_doc->mesh(ref.index).textureAssets.size());
            QMenu menu(this);
            QAction *renameAction = menu.addAction(tr("Rename"));
            renameAction->setEnabled(hasAsset);
            connect(renameAction, &QAction::triggered, this, [this, item = itemUnderCursor] {
                editTextureName(item);
            });
            QAction *setAction = menu.addAction(tr("Set Texture from File..."));
            setAction->setEnabled(hasAsset);
            connect(setAction, &QAction::triggered, this, [this, meshIndex = ref.index, textureIndex] {
                replaceMeshTexture(meshIndex, textureIndex);
            });
            QAction *saveAction = menu.addAction(tr("Save Texture..."));
            saveAction->setEnabled(hasAsset);
            connect(saveAction, &QAction::triggered, this, [this, meshIndex = ref.index, textureIndex]() {
                saveMeshTexture(meshIndex, textureIndex);
            });
            menu.addSeparator();
            // Remove Textures on this one (numbered from 1); the image file on disk stays.
            QAction *removeAction = menu.addAction(tr("Remove"));
            removeAction->setEnabled(hasAsset);
            connect(removeAction, &QAction::triggered, this, [this, meshIndex = ref.index, textureIndex] {
                m_doc->setCurrentMeshIndex(meshIndex);
                requestFilterRun(QStringLiteral("remove_textures"),
                                 QVariantMap{ { QStringLiteral("texture"), textureIndex + 1 } });
            });
            menu.exec(event->globalPos());
            return;
        }
    }

    // Right-click on a scalar row
    if (itemUnderCursor && itemUnderCursor->parent() && itemUnderCursor->data(0, kRoleScalarName).isValid()) {
        const ScalarRowRef scalar = scalarRowRef(itemUnderCursor);
        const bool isCurrent = scalar.meshIndex >= 0 && scalar.meshIndex < m_doc->meshCount()
            && scalar.name == MeshScalars::currentName(m_doc->mesh(scalar.meshIndex),
                                                       MeshScalars::Element(scalar.element));
        QMenu menu(this);
        QAction *currentAction = menu.addAction(tr("Set as Current Scalar"));
        currentAction->setEnabled(!isCurrent);
        connect(currentAction, &QAction::triggered, this, [this, scalar] {
            requestScalarFilterRun(scalar, QStringLiteral("set_current_scalar"));
        });
        QAction *renameAction = menu.addAction(tr("Rename..."));
        connect(renameAction, &QAction::triggered, this, [this, scalar] {
            bool ok = false;
            const QString newName = QInputDialog::getText(
                this, tr("Rename Scalar"), tr("New name (letters, digits and underscores):"),
                QLineEdit::Normal, scalar.name, &ok).trimmed();
            if (ok && !newName.isEmpty() && newName != scalar.name)
                requestScalarFilterRun(scalar, QStringLiteral("rename_scalar"), { { QStringLiteral("newName"), newName } });
        });
        menu.addSeparator();
        QAction *removeAction = menu.addAction(tr("Remove"));
        connect(removeAction, &QAction::triggered, this, [this, scalar] {
            requestScalarFilterRun(scalar, QStringLiteral("remove_scalar"));
        });
        menu.exec(event->globalPos());
        return;
    }

    // Right-click on a plane child item
    if (itemUnderCursor && itemUnderCursor->parent()) {
        bool planeOk = false;
        const int planeIndex = itemUnderCursor->data(0, kRolePlaneIndex).toInt(&planeOk);
        if (planeOk) {
            const LayerItemRef ref = layerRefForItem(itemUnderCursor);
            if (ref.kind == LayerItemKind::Raster && ref.index >= 0
                && planeIndex < int(m_doc->raster(ref.index).planes.size())) {
                QMenu menu(this);
                const Document::RasterEntry &entry = m_doc->raster(ref.index);
                QAction *setPlaneAction = menu.addAction(tr("Set as Current Plane"));
                setPlaneAction->setEnabled(entry.currentPlaneIndex != planeIndex);
                connect(setPlaneAction, &QAction::triggered, this,
                    [this, rasterIndex = ref.index, planeIndex]() {
                        m_doc->setCurrentRasterPlaneIndex(rasterIndex, planeIndex);
                    });
                const RasterPlane &plane = entry.planes[size_t(planeIndex)];
                QAction *saveAction = menu.addAction(tr("Save Plane Image..."));
                saveAction->setEnabled(!plane.image.isNull());
                connect(saveAction, &QAction::triggered, this,
                    [this, rasterIndex = ref.index, planeIndex]() {
                        savePlaneImage(rasterIndex, planeIndex);
                    });
                menu.exec(event->globalPos());
                return;
            }
        }
    }

    const LayerItemRef ref = layerRefAt(event->pos());
    if (ref.kind == LayerItemKind::Raster && ref.index >= 0) {
        QMenu menu(this);
        QAction *currentAction = menu.addAction(tr("Set Current Raster"));
        currentAction->setEnabled(
            m_doc->currentLayerKind() != CurrentLayerKind::Raster
            || ref.index != m_doc->currentRasterIndex());
        connect(currentAction, &QAction::triggered, this, [this, index = ref.index]() {
            m_doc->setCurrentRasterIndex(index);
        });
        const Document::RasterEntry &entry = m_doc->raster(ref.index);
        const RasterPlane *plane = entry.currentPlane();
        QAction *saveAction = menu.addAction(tr("Save Current Plane Image..."));
        saveAction->setEnabled(plane != nullptr && !plane->image.isNull());
        connect(saveAction, &QAction::triggered, this,
            [this, index = ref.index]() {
                savePlaneImage(index, m_doc->raster(index).currentPlaneIndex);
            });
        // The filter acts on the current raster, so this one becomes current first.
        QAction *importAction = menu.addAction(tr("Import Image to Raster..."));
        connect(importAction, &QAction::triggered, this, [this, index = ref.index]() {
            m_doc->setCurrentRasterIndex(index);
            emit filterActionRequested(QStringLiteral("meshlab2.filter.layer::import_image_to_current_raster"));
        });
        QAction *removeAction = menu.addAction(tr("Remove Raster"));
        connect(removeAction, &QAction::triggered, this, [this, index = ref.index]() {
            m_doc->removeRaster(index);
        });
        menu.exec(event->globalPos());
        return;
    }

    const std::vector<Document::FilterInfo> infos = m_doc->filterInfos();
    const auto isLayerFilter = [](const Document::FilterInfo &info) {
        return info.descriptor.categories.contains(QStringLiteral("Document/Layer"), Qt::CaseInsensitive);
    };
    QMenu menu(this);
    // A filter as a menu entry; it opens in the filter panel, or runs at once if it has no
    // parameters. The filters act on the current mesh, so the row under the pointer, if any,
    // is made current first.
    const auto addFilter = [&](const Document::FilterInfo &info, int meshIndex, const QString &label = {}) {
        QAction *action = menu.addAction(label.isEmpty() ? info.descriptor.name : label);
        // Whether it applies was decided on the current mesh; on another row the filter panel
        // says why, if it does not.
        action->setEnabled(info.applicable || (meshIndex >= 0 && meshIndex != m_doc->currentMeshIndex()));
        if (!info.applicable && !info.applicabilityError.isEmpty())
            action->setToolTip(info.applicabilityError);
        connect(action, &QAction::triggered, this, [this, key = info.key, meshIndex]() {
            if (meshIndex >= 0 && meshIndex < m_doc->meshCount())
                m_doc->setCurrentMeshIndex(meshIndex);
            emit filterActionRequested(key);
        });
        return action;
    };

    if (ref.kind != LayerItemKind::Mesh || ref.index < 0 || ref.index >= m_doc->meshCount()) {
        // Not on a layer: every layer filter, acting on the current layer.
        for (const Document::FilterInfo &info : infos)
            if (isLayerFilter(info))
                addFilter(info, -1);
        if (!menu.isEmpty())
            menu.exec(event->globalPos());
        return;
    }

    // On a mesh row, what is done to that one layer comes first, most used at the top and the
    // removal last: name and copy, file, look and sets, the layers made from it, the layers taken
    // together, and Remove. Raster filters are left out.
    const int index = ref.index;
    const auto filterById = [&](QLatin1StringView id) -> const Document::FilterInfo * {
        for (const Document::FilterInfo &info : infos)
            if (info.descriptor.id == id)
                return &info;
        return nullptr;
    };
    const QLatin1StringView placed[] = { QLatin1StringView("rename_current_mesh_layer"),
                                         QLatin1StringView("duplicate_current_layer"),
                                         QLatin1StringView("set_random_layer_color"),
                                         QLatin1StringView("remove_current_mesh_layer") };

    connect(menu.addAction(tr("Rename")), &QAction::triggered, this, [this, index] { editMeshName(index); });
    if (const Document::FilterInfo *info = filterById(placed[1]))
        addFilter(*info, index, tr("Duplicate"))->setShortcut(kDuplicateLayerShortcut);
    menu.addSeparator();

    QAction *saveAction = menu.addAction(tr("Save Mesh..."));
    saveAction->setShortcut(QKeySequence::Save);
    connect(saveAction, &QAction::triggered, this, [this, index] {
        m_doc->setCurrentMeshIndex(index);
        emit saveMeshRequested();
    });
    QAction *reloadAction = menu.addAction(tr("Reload"));
    reloadAction->setEnabled(!m_doc->mesh(index).sourcePath.isEmpty());
    connect(reloadAction, &QAction::triggered, this, [this, index] {
        m_doc->setCurrentMeshIndex(index);
        emit reloadMeshRequested();
    });
    // Only for a layer read from a file whose format has load options.
    const QString sourcePath = m_doc->mesh(index).sourcePath;
    if (!sourcePath.isEmpty() && !m_doc->loadParameters(sourcePath).empty()) {
        connect(menu.addAction(tr("Reload with Options...")), &QAction::triggered, this, [this, index] {
            m_doc->setCurrentMeshIndex(index);
            emit reloadMeshWithOptionsRequested();
        });
    }
    menu.addSeparator();

    if (const Document::FilterInfo *info = filterById(placed[2]))
        addFilter(*info, index);
    addVisibilitySetActions(menu, index);

    // The rest of the layer filters, by name: first those that work on this layer, then those
    // that take the document's layers together.
    for (MeshFilterInputDomain domain : { MeshFilterInputDomain::SingleMesh, MeshFilterInputDomain::WholeDocument }) {
        std::vector<const Document::FilterInfo *> group;
        for (const Document::FilterInfo &info : infos)
            if (isLayerFilter(info) && info.descriptor.inputDomain == domain
                && std::find(std::begin(placed), std::end(placed), info.descriptor.id) == std::end(placed))
                group.push_back(&info);
        std::sort(group.begin(), group.end(), [](auto *a, auto *b) { return a->descriptor.name < b->descriptor.name; });
        menu.addSeparator();
        for (const Document::FilterInfo *info : group)
            addFilter(*info, index);
    }
    menu.addSeparator();
    if (const Document::FilterInfo *info = filterById(placed[3]))
        addFilter(*info, index, tr("Remove"));
    menu.exec(event->globalPos());
}

void LayerWidget::editMeshName(int meshIndex)
{
    if (m_viewMode == ViewMode::Tree) {
        for (int i = 0; i < m_meshTree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = m_meshTree->topLevelItem(i);
            if (layerRefForItem(item).index == meshIndex) {
                m_meshTree->editItem(item, 0);
                return;
            }
        }
        return;
    }
    // The table's name column (1) carries the layer index.
    for (int row = 0; row < m_meshTable->rowCount(); ++row) {
        QTableWidgetItem *item = m_meshTable->item(row, 1);
        if (item && item->data(kRoleMeshIndex).toInt() == meshIndex) {
            m_meshTable->editItem(item);
            return;
        }
    }
}

void LayerWidget::replaceMeshTexture(int meshIndex, int assetIndex)
{
    // The file dialog asks for what the filter's own file parameter asks for.
    QStringList nameFilters;
    for (const Document::FilterInfo &info : m_doc->filterInfos())
        if (info.descriptor.id == QLatin1StringView("set_texture_from_file"))
            for (const MeshFilterParameterDescriptor &param : info.descriptor.parameters)
                if (param.id == QLatin1StringView("textureFile"))
                    nameFilters = param.fileNameFilters;
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Set Texture from File"),
        FileDialogDirectory::startingPath(QStringLiteral("texture"), QString()),
        nameFilters.join(QStringLiteral(";;")));
    if (path.isEmpty() || meshIndex >= m_doc->meshCount())
        return;
    FileDialogDirectory::remember(QStringLiteral("texture"), path);
    m_doc->setCurrentMeshIndex(meshIndex);
    // The filter numbers textures from 1, as Rename Texture does; 0 would replace them all.
    requestFilterRun(QStringLiteral("set_texture_from_file"),
                     QVariantMap{ { QStringLiteral("textureFile"), path },
                                  { QStringLiteral("texture"), assetIndex + 1 } });
}
