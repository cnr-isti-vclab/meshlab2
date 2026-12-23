#pragma once

#include "interactivetool.h"
#include "selectionshortcuts.h"

#include <QPoint>
#include <QVariantMap>
#include <QVector>
#include <QVector3D>

#include <cstdint>
#include <optional>

class QRubberBand;
class QWidget;

// Session tool: drag a rectangle to select the current mesh's faces (by centroid), vertices
// or edges. On release it commits exactly one select_by_screen_rectangle filter call
// (camera + normalized rect) → one undo node, fully scriptable. Modifiers:
// Shift = add, Ctrl = subtract, otherwise replace. A click without a drag commits one
// select_by_screen_point call, which toggles the one element under it (Shift only adds, Ctrl
// only subtracts). Its options (controls(), the strip's buttons): Faces (F), Vertices (V) or
// Edges (E), Visible Only (B), growth to whole Components (C) or whole UV Islands (T), and the
// Lasso (P).
//
// All (A), None (N), Invert (I), Dilate (+), Erode (-) and Remove (X) edit the selection
// already made, each by running one ordinary selection filter on whichever of faces, vertices
// or edges the tool is picking (see selectionshortcuts.h).
//
// The lasso: click the corners, then close it with a double click, Enter, or a click on the
// first corner; Backspace takes back the last corner, Esc drops the polygon. It commits one
// select_by_screen_polygon call, and the modifiers and the options apply to it as to the
// rectangle.
//
// Path (L), with Edges in the 3D view: each click after the first selects the shortest chain of
// edges from the last point, by one select_edges_by_shortest_path call (Ctrl subtracts it), and
// Backspace lets the next click start elsewhere. The last point is no gesture in flight: the
// camera stays available between clicks, to follow a cut around the model.
class RubberBandSelectTool final : public InteractiveTool
{
public:
    QString id() const override;
    QString name() const override;
    QString statusHint() const override;
    QString iconPath() const override;
    QCursor cursor() const override;
    bool supportsUvView() const override { return true; }

    void deactivate(bool commit) override;
    bool mousePress(QMouseEvent *e) override;
    bool mouseMove(QMouseEvent *e) override;
    bool mouseRelease(QMouseEvent *e) override;
    bool mouseDoubleClick(QMouseEvent *e) override;
    bool keyPress(QKeyEvent *e) override;
    std::vector<ToolControl> controls() const override;
    bool isControlChecked(const QString &id) const override;
    bool isControlEnabled(const QString &id) const override;
    void triggerControl(const QString &id, Qt::KeyboardModifiers modifiers) override;
    void cancelGesture() override;
    void paintOverlay(QPainter &painter) override;
    void onSurfacePicked(const SurfacePick &result) override;
    bool gestureInFlight() const override { return m_dragging || !m_polygon.isEmpty(); }

private:
    void endDrag();
    void runEditingShortcut(int key);
    // Runs the selection filter for a region the caller has put in `regionParams`
    // (rect_* or polygon), with everything else -- the camera, the elements, the mode
    // from `modifiers`, visible-only and the growth -- filled in here.
    void commitSelection(const QString &filterId, QVariantMap regionParams,
                         Qt::KeyboardModifiers modifiers);
    void commitPolygon(Qt::KeyboardModifiers modifiers);
    // A point of the view in the filter's screen coordinates: [0, 1] across the rect the scene is
    // drawn in (RenderWidget::sceneRect, which leaves out the histogram's strip), y up.
    QPointF normalizedScenePoint(const QPoint &widgetPos) const;
    void clearPolygon();
    void updateLassoOverlay();

    // Visible Only works on faces and edges in the 3D view: nothing hides anything in the UV view.
    // The option keeps its value where it does not apply.
    bool canPickVisibleOnly() const;
    bool picksVisibleOnly() const { return m_visibleOnly && canPickVisibleOnly(); }

    // Path only works on the edges of a surface in the 3D view; elsewhere that shape acts as the
    // rectangle.
    bool canPickPath() const;
    bool picksPath() const { return m_shape == Shape::Path && canPickPath(); }
    // The last point of the path, unless another layer has become current since.
    bool hasPathStart() const;

    enum class Shape { Rectangle, Polygon, Path };
    Shape m_shape = Shape::Rectangle;
    QVector<QPoint> m_polygon;   // the corners clicked so far, in view pixels
    QPoint m_hover;              // where the pointer is, for the closing edge
    bool m_swallowRelease = false;
    QWidget *m_lassoOverlay = nullptr;

    struct PathPoint {
        std::uint64_t meshId = 0;
        QVector3D position;      // of a vertex, in the layer's coordinates
    };
    std::optional<PathPoint> m_pathStart;
    bool m_pathSubtract = false; // what the click being picked asked for

    QRubberBand *m_band = nullptr;
    QPoint m_origin;
    bool m_dragging = false;
    SelectionElement m_element = SelectionElement::Face;
    bool m_visibleOnly = false; // faces and edges: keep only those not occluded from the viewpoint
    bool m_touch = false;       // faces and edges: take any the region touches, not just centers
    // What the hit set grows to, the filter's expand_to. C and T each toggle their own
    // choice, so pressing one switches the other off.
    enum class Expansion { None, Components, UvIslands };
    Expansion m_expansion = Expansion::None;
};
