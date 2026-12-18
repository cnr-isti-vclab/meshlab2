#pragma once

#include "renderingsettings.h"
#include "renderwidget_internal.h"
#include "meshgpuresourcecache.h"
#include "qualityrange.h"
#include "camerashot.h"
#include "viewgrid.h"
#include "viewtrackball.h"
#include "viewstate.h"
#include "document_undo_types.h"
#include <QRhiWidget>
#include <rhi/qrhi.h>
#include <QElapsedTimer>
#include <QMatrix3x3>
#include <QMatrix4x4>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QString>
#include <QVector2D>
#include <QVector4D>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <functional>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

class Document;
class InteractiveTool;
class RenderOverlayPanel;
class ToolStrip;
class ViewAxisGizmo;
class LightGizmo;
class QLabel;
class QPixmap;
class QListWidget;
class QTimer;

struct PeerViewCamera {
    QMatrix4x4 view;
    QMatrix4x4 proj;
    QSize viewportSize;
    float nearDist = 0.0f;
    float farDist = 0.0f;
};

// A single geometry capture. Rows run from the top left and depth is
// -view-space Z in model units. The mask is 255 on geometry and 0 elsewhere.
struct SnapshotDepth {
    std::vector<float> values;
    std::vector<float> normals; // Optional, interleaved signed view-space XYZ.
    QImage mask;
};

class RenderWidget : public QRhiWidget
{
    Q_OBJECT
public:
    enum class ViewMode {
        Scene3D,
        ParametrizationUV,
        RasterImage
    };

    explicit RenderWidget(Document *doc, QWidget *parent = nullptr);
    Document *document() const { return m_doc; }
    // Interactive tool support. The active tool (if any) gets first crack at
    // mouse/key events in Scene3D mode before the camera trackball.
    void setActiveTool(InteractiveTool *tool);
    InteractiveTool *activeTool() const { return m_activeTool; }
    // Whether this (tool-owning) view is the current/active view. When false the
    // tool is auto-suspended: the mouse drives the camera, but the tool stays
    // owned here and the persistent badge shows it as suspended.
    void setToolOwnerIsCurrent(bool current);
    // Shows a history state's snapshot over the view, marked as a preview, until
    // hideStatePreview(); the scene underneath is not touched.
    void showStatePreview(const QPixmap &snapshot, const QString &label);
    void hideStatePreview();
    // Schedules a GPU surface pick at the given pixel; the result is delivered
    // asynchronously to the active tool's onSurfacePicked().
    void requestSurfacePick(QPoint pixel);
    // Whether this is the current view, and whether to mark it as such (only when there are
    // several). A press in a view that is not current only makes it current.
    void setCurrentView(bool current, bool showIndicator);
    void resetCameraToScene();
    // Recenters the trackball on the current mesh's selection barycenter and
    // zooms to frame it. Returns false if there is no selection (Scene3D only).
    bool centerCameraOnSelection();
    // Turns the camera about its eye and sets its field of view so that the visible layers
    // fill the view exactly, without moving the eye (ViewTrackball::frameFromEye), animated.
    ViewTrackball::EyeFraming frameSceneFromEye();
    // The camera that framing would arrive at, without going there. With `fitAspect` the
    // scene also chooses the aspect (width over height), touching all four sides, and
    // `aspect` returns it; otherwise it is the view's.
    ViewTrackball::EyeFraming fitSceneFromEye(ViewTrackball::State &camera, float &aspect, bool fitAspect) const;
    // Moves the camera to `target`, animated: about the eye when it keeps the eye, orbiting
    // otherwise. How a filter's camera reaches the view (MeshFilterRunResult::cameraState).
    void animateCameraTo(const ViewTrackball::State &target);
    const RenderSettings &renderSettings() const { return m_renderSettings; }
    void setRenderSettings(const RenderSettings &settings);
    QString cameraStateJson() const;
    bool applyCameraStateJson(const QString &jsonText, QString *errorMessage = nullptr);
    QString renderStateJson() const;
    bool applyRenderStateJson(const QString &jsonText, QString *errorMessage = nullptr);
    ViewMode viewMode() const { return m_viewMode; }
    // UV view state (for UV-space tool operations).
    QVector2D uvPan() const { return m_uvPan; }
    float uvZoom() const { return m_uvZoom; }
    bool canSwitchToViewMode(ViewMode mode, QString *errorMessage = nullptr) const;
    bool setViewMode(ViewMode mode, QString *errorMessage = nullptr);
    // One tile of the current layer arrangement: a rectangle of the view, and the single
    // layer shown in it. meshIndex is -1 for the whole-view tile of the overlay
    // arrangement, which means "every visible layer" -- so callers written for the grid
    // need no separate path for the classic view.
    struct ViewTile {
        QRect rect;         // y down from the top-left, in the caller's own units
        int meshIndex = -1;
    };
    // Tiles in the coordinate system of `viewportSize`: pass a device-pixel size to place a
    // GPU viewport, a logical one to hit-test the mouse. Always at least one tile.
    std::vector<ViewTile> viewTiles(const QSize &viewportSize) const;
    // The tile `point` (logical pixels) falls in, or -1 for a point in a gutter. The whole
    // view is one tile in the overlay arrangement, so this is 0 there for any point inside.
    int viewTileAt(const QPoint &point) const;
    // The raster whose camera frustum, as the 3D view draws it, passes within a few pixels of
    // `point` (logical pixels), the nearest if several do; -1 if none, or if raster cameras are
    // not drawn. A click there makes that raster current.
    int rasterFrustumAt(const QPoint &point) const;
    // True when the view is actually drawing a grid: the setting asks for one *and* there
    // is more than one tile to draw. One tile is the overlay arrangement by any other name.
    bool isLayerGridActive() const;
    bool meshVisible(int index) const;
    void setMeshVisible(int index, bool visible);
    std::vector<bool> meshVisibilityState() const { return m_meshVisibility; }
    void setMeshVisibilityState(const std::vector<bool> &visibility);
    void copyPerMeshRenderModesFrom(const RenderWidget *other);
    bool helpOverlayVisible() const { return m_helpOverlayVisible; }
    void setHelpOverlayVisible(bool visible);
    void toggleHelpOverlayVisible() { setHelpOverlayVisible(!m_helpOverlayVisible); }
    // The key that resets the camera. Ctrl+H where the platform leaves it free; on macOS Ctrl is
    // Cmd, and Cmd+H hides the application, so it takes Shift as well. One place, so the menu
    // and the quick help say the same thing.
    static QKeySequence resetCameraShortcut();
    // The key of Frame Scene from Here (frameSceneFromEye), for the menu and the quick help.
    static QKeySequence frameSceneFromEyeShortcut();
    Projection projection() const { return m_trackball.projection(); }
    // Switches this view between perspective and orthographic (3D mode only), with a status
    // line saying which it is now. The view keeps framing the same height at its orbit centre.
    void setProjection(Projection projection);
    void showQualityVisualization(int meshIndex, QualityElement element);
    void showTextureVisualization(int meshIndex);
    void showEdgeColorVisualization(int meshIndex);
    void showPerMeshColorVisualization(int meshIndex);
    void showVertexColorVisualization(int meshIndex);

    ViewState captureViewState() const;
    void restoreViewState(const ViewState &vs, bool restoreCamera = true);
    // Puts the view back as a newly created one is: default render settings (seeded from the
    // preferences), no per-layer render modes, the default camera and projection, headlight,
    // 3D mode, and the UV and raster views fitted again. The camera is framed on whatever
    // arrives next. Used by File > New.
    void resetToDefaults();
    ViewTrackball::State trackballState() const { return m_trackball.state(); }
    void applySynchronizedTrackballState(const ViewTrackball::State &state);
    // The light is set in view space and turns with the camera, so views that share a camera
    // share it too: camera sync and split views carry it along.
    QQuaternion lightRotation() const { return m_lightRotation; }
    void setLightRotation(const QQuaternion &rotation);
    QVector3D trackballCenter() const { return m_trackball.center(); }
    QVector3D cameraEyePosition() const { return m_trackball.cameraEyePosition(); }
    QVector3D cameraViewDirection() const { return m_trackball.cameraViewDirection(); }
    // The view as one full-frame camera: perspective, or orthographic with the view volume of
    // the orthographic trackball (an orthographic shot's viewpoint may sit behind the orbit
    // eye, so that the whole scene is in front of it).
    CameraShot cameraShotForViewport(const QSize &pixelSize) const;
    // Offscreen render — blocks until one frame is ready, then grabs the framebuffer.
    // Set transparentBackground=true to clear the color buffer to (0,0,0,0).
    bool canCaptureSnapshotDepth() const;
    QImage renderOffscreenToImage(const QSize &pixelSize,
                                   bool transparentBackground = false,
                                   QString *errorMessage = nullptr,
                                   SnapshotDepth *depth = nullptr,
                                   bool includeNormals = false);
    void setPeerViewCameraProvider(std::function<std::vector<PeerViewCamera>()> provider);
    bool showViewFrustumsEnabled() const { return m_renderSettings.showViewCameras; }
    float nearClipDistance() const { return m_trackball.nearClipPlaneDistance(); }
    float farClipDistance() const { return m_trackball.farClipPlaneDistance(); }
    QMatrix4x4 viewMatrix() const { return m_trackball.viewMatrix(); }
    // Where the 3D content is drawn, in widget pixels: the whole view, less the quality
    // histogram's strip while it is shown. A tool measures the screen against this, not against
    // the widget, or with the strip shown a selection lands to one side of what it was drawn on.
    QRect sceneRect() const { return sceneContentRect(size()); }
    // The graphics backend the view draws with, null until it has drawn: for the System tab of
    // the About box and the log line that says what MeshLab runs on.
    using QRhiWidget::rhi;
    QMatrix4x4 projectionMatrix() const {
        const QRect scene = sceneRect();
        return m_trackball.projectionMatrix(float(scene.width()) / float(qMax(1, scene.height())));
    }
    // A world point's position in widget pixels, through the camera the scene is drawn with.
    // False when it is behind the eye.
    bool projectToWidget(const QVector3D &world, QPointF &widgetPos) const;
    // In the raster view: where a widget position falls on the current raster's image, and
    // back, with the image from (0, 0) at its top-left corner to (1, 1), as panned and zoomed.
    QPointF widgetToRasterImage(const QPointF &widgetPos) const;
    QPointF rasterImageToWidget(const QPointF &imagePos) const;
    // Where the raster view draws the active tool's loupes (InteractiveTool::loupes), in
    // widget pixels and in the same order: squares side by side in the top-right corner of the
    // scene, or the top-left while the pointer is over that corner, view.loupeSize pixels
    // across. Empty outside the raster view, and while the pointer is out of the view with no
    // gesture under way. How much they magnify is view.loupeMagnification.
    std::vector<QRect> toolLoupeRects() const;
    // Whether the active tool gets input and draws in this view as it is now: all tools in
    // the 3D scene, those that opt in in the UV and raster views, none in a grid of tiles.
    bool toolAllowedInCurrentMode() const;

    // How opaque a layer is drawn in this view, 0 to 1: a mesh's fill opacity (its plain or PBR
    // fill, as the Opacity of the render panel), or a raster's opacity over the scene in the
    // raster view. Ctrl+wheel and the layer panel's sliders set it; any other kind reads 1.
    float layerOpacity(CurrentLayerKind kind, int index) const;
    void setLayerOpacity(CurrentLayerKind kind, int index, float opacity);

signals:
    void frameRendered(float cpuMs, float gpuMs, bool gpuTimingSupported, bool gpuSampleValid);
    void trackballCenterPicked(const QVector3D &worldPos);
    void viewActivated(RenderWidget *view);
    void cameraStateChanged(RenderWidget *view);
    // Emitted when the user presses Esc while a tool is active; MainWindow
    // unchecks the toolbar/menu action and clears the active tool.
    void toolExitRequested();
    // A layer's opacity in this view changed, by any route (layer panel, render panel,
    // Ctrl+wheel, a render state): the layer panel's sliders follow it.
    void layerOpacityChanged();

protected:
    void initialize(QRhiCommandBuffer *cb) override;
    void render(QRhiCommandBuffer *cb) override;
    void resizeEvent(QResizeEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    // Let Tab reach keyPressEvent (tool suspend toggle) instead of moving focus.
    bool focusNextPrevChild(bool next) override { (void)next; return false; }

private:
    // MeshRenderMode is now the public PerMeshRenderSettings type.
    using MeshRenderMode = PerMeshRenderSettings;
    using MainUbufMaterialOverrides = RenderWidgetInternal::MainUbufMaterialOverrides;
    class FillRenderServices;
    class FillMaterialRenderer;
    class PlainFillRenderer;
    class PbrFillRenderer;
    struct SceneFillDrawItem {
        int meshIndex;
        QRhiGraphicsPipeline *pipeline = nullptr;
        const FillMaterialRenderer *materialRenderer = nullptr;
        PerMeshRenderSettings meshSettings;
        MeshGpuResourceCache::FillPassView fillView;
    };
    struct SceneFillFramePlan {
        QSize pixelSize;
        QMatrix4x4 proj;
        QMatrix4x4 view;
        QVector3D lightDir;
        std::vector<SceneFillDrawItem> fillItems;

        bool hasDrawItems() const { return !fillItems.empty(); }
    };
    struct SceneBufferDrawItem {
        int meshIndex = -1;
        QRhiGraphicsPipeline *pipeline = nullptr;
        PerMeshRenderSettings meshSettings;
        QRhiBuffer *vertexBuffer = nullptr;
        int vertexCount = 0;
        // Non-zero only for the bounding box, whose buffer holds both of its styles back
        // to back so that switching style costs a draw range rather than a rebuild.
        int firstVertex = 0;
    };
    struct SceneRasterBackplateDrawItem {
        int rasterIndex = -1;
        QSize imageSize;
        QRhiShaderResourceBindings *srb = nullptr;
        bool fitToViewport = true;
    };
struct SceneRasterProjectedDrawItem {
    int rasterIndex = -1;
    QRhiShaderResourceBindings *srb = nullptr;
    QRhiBuffer *vertexBuffer = nullptr;
    int vertexCount = 0;
    bool isCurrent = false;
};
    struct SceneSelectionDrawItem {
        int meshIndex = -1;
        bool drawFaces = false;
        bool drawVertices = false;
        bool drawEdges = false;
        MeshGpuResourceCache::SelectionPassView selectionView;
        float pointSize = 0.0f;   // selected vertices, in pixels
    };
    enum class SceneDecoratorDrawKind {
        Line,
        FatLine,
        Point
    };
    struct SceneDecoratorDrawItem {
        int meshIndex = -1;
        int slot = -1;
        SceneDecoratorDrawKind kind = SceneDecoratorDrawKind::Line;
        QColor color;
        float width = 1.0f;
        QRhiBuffer *vertexBuffer = nullptr;
        int vertexCount = 0;
    };
    struct SceneFillFrameContext {
        const FillRenderServices &services;
        QRhiCommandBuffer *cb;
        const QSize &pixelSize;
        const QMatrix4x4 &proj;
        const QMatrix4x4 &view;
        const QVector3D &lightDir;
    };
    struct SceneFillDrawContext {
        const SceneFillFrameContext &frame;
        const SceneFillDrawItem &item;
    };
    struct RenderFramePlan {
        ViewMode viewMode = ViewMode::Scene3D;
        QSize pixelSize;
        // Where in the render target this plan draws, y down from the top-left, and how
        // big the whole target is. Equal to (0,0,pixelSize) for the single tile of the
        // overlay arrangement, which is why every pass could ignore them until now.
        QRect viewportRect;
        QSize targetPixelSize;
        QMatrix4x4 proj;
        QMatrix4x4 view;
        QVector3D lightDir;
        float rasterOpacity = 1.0f;
        float rasterZoom = 1.0f;
        QVector2D rasterPan = QVector2D(0.5f, 0.5f);
        SceneFillFramePlan sceneFill;
        std::vector<SceneRasterBackplateDrawItem> rasterBackplateItems;
        std::vector<SceneRasterProjectedDrawItem> rasterProjectedItems;
        std::vector<SceneBufferDrawItem> wireItems;
        std::vector<SceneBufferDrawItem> edgeItems;
        std::vector<SceneBufferDrawItem> boundingBoxItems;
        std::vector<SceneBufferDrawItem> pointItems;
        std::vector<SceneSelectionDrawItem> selectionItems;
        std::vector<SceneDecoratorDrawItem> decoratorItems;

        bool hasFillPass() const { return sceneFill.hasDrawItems(); }
        bool hasRasterBackplatePass() const { return !rasterBackplateItems.empty(); }
        bool hasRasterProjectedPass() const { return !rasterProjectedItems.empty(); }
        bool hasWirePass() const { return !wireItems.empty(); }
        bool hasEdgesPass() const { return !edgeItems.empty(); }
        bool hasBoundingBoxPass() const { return !boundingBoxItems.empty(); }
        bool hasPointsPass() const { return !pointItems.empty(); }
        bool hasSelectionPass() const { return !selectionItems.empty(); }
        bool hasDecoratorPass() const { return !decoratorItems.empty(); }

        bool hasSceneDrawItems() const
        {
            return hasFillPass() || hasWirePass() || hasEdgesPass() || hasBoundingBoxPass()
                || hasPointsPass() || hasSelectionPass() || hasDecoratorPass()
                || hasRasterBackplatePass() || hasRasterProjectedPass();
        }

        QRhiViewport rhiViewport() const
        {
            return RenderWidgetInternal::rhiViewportFor(viewportRect, targetPixelSize);
        }
    };
    struct RenderMeshPassRequests {
        int meshIndex = -1;
        PerMeshRenderSettings meshSettings;
        bool fill = false;
        bool wire = false;
        bool edges = false;
        bool boundingBox = false;
        bool points = false;
        bool selection = false;
        bool decoratorNormals = false;
        bool decoratorBoundaries = false;

        bool decorators() const { return decoratorNormals || decoratorBoundaries; }

        bool hasMeshResourceRequests() const
        {
            return fill || wire || edges || boundingBox || points || selection || decorators();
        }
    };
    struct RenderFramePassRequests {
        std::vector<RenderMeshPassRequests> meshes;
        std::vector<int> rasterBackplates;
        std::vector<int> rasterProjected;
        bool fill = false;
        bool wire = false;
        bool edges = false;
        bool boundingBox = false;
        bool points = false;
        bool selection = false;
        bool decoratorNormals = false;
        bool decoratorBoundaries = false;

        bool hasVisibleMeshes() const { return !meshes.empty(); }
        bool hasRasterBackplates() const { return !rasterBackplates.empty(); }
        bool hasRasterProjected() const { return !rasterProjected.empty(); }
        bool hasRasters() const { return hasRasterBackplates() || hasRasterProjected(); }
        bool decorators() const { return decoratorNormals || decoratorBoundaries; }
        bool hasSimpleBufferRequests() const
        {
            return wire || edges || boundingBox || points;
        }
        bool hasMeshResourceRequests() const
        {
            return fill || wire || edges || boundingBox || points || selection || decorators();
        }
    };
    struct RenderFrameRequest {
        ViewMode viewMode = ViewMode::Scene3D;
        QSize pixelSize;
        QRect viewportRect;
        QSize targetPixelSize;
        QMatrix4x4 proj;
        QMatrix4x4 view;
        QVector3D lightDir;
        float rasterOpacity = 1.0f;
        float rasterZoom = 1.0f;
        QVector2D rasterPan = QVector2D(0.5f, 0.5f);
        RenderFramePassRequests passes;
    };

    // The tile whose camera the single-camera overlays follow -- trackball gizmo, current
    // layer outline, bounding-box corner labels, tool lines. The current layer's tile when
    // it has one, otherwise the first.
    int referenceTileIndex(const std::vector<ViewTile> &tiles) const;
    // True when `meshIndex` belongs in `tile` (every visible layer for the overlay tile).
    static bool tileShowsMesh(const ViewTile &tile, int meshIndex);
    // The tile under `pos` in logical pixels, falling back to the reference tile for a point
    // in a gutter, so this always names a usable rectangle.
    QRect navigationTileRectAt(const QPointF &pos) const;
    // The layer shown in the tile under `point` (logical pixels), or -1 when the point is in
    // a gutter or the view is not showing a grid.
    int layerAtViewPoint(const QPoint &point) const;
    // Captions naming each tile's layer, and the marker on the current layer's tile. A grid
    // without them is a contact sheet you cannot read: every tile looks like a view of the
    // same scene until something says which layer it holds.
    void updateTileOverlays();
    // Draws the same captions into a finished capture, which the labels above cannot reach:
    // they are widgets, and a capture is the GPU frame alone.
    void paintTileCaptions(QImage &image) const;
    void createOverlayButtons();
    void layoutOverlayButtons();
    // Move the camera onto the given world axis, keeping center and distance.
    void snapCameraToAxis(const QVector3D &axis);
    // The light gizmo for the current light, lit under the current layer's back-lighting mode,
    // or, while the drag turns the environment, the environment as a mirror ball.
    void showLightGizmo();
    // The view-space rotation a light drag by `delta` pixels applies: the widget as a trackball
    // of radius min(w, h) / 2, the turned thing following the cursor.
    QQuaternion lightDragRotation(const QPointF &delta) const;
    // Whether a Ctrl+Shift drag turns the environment rather than the headlight: when the current
    // layer is drawn with the PBR material, which the environment lights. Alt swaps the two.
    bool lightDragTurnsEnvironment(Qt::KeyboardModifiers modifiers) const;
    void beginGizmoOrbit(const QPointF &pos);
    void updateGizmoOrbit(const QPointF &pos);
    void endGizmoOrbit();
    void showInteractionStatusOverlay(const QString &text, bool persistent = false);
    // Ctrl+wheel: the current mesh's or raster's opacity, five percent a notch, with a readout.
    void stepCurrentLayerOpacity(CurrentLayerKind kind, float steps);
    // A projection or view-projection matrix, written for OpenGL, as the backend wants it:
    // QRhi::clipSpaceCorrMatrix() maps clip depth [-1, 1] to [0, 1] on Metal and Direct3D and
    // flips Y on Vulkan. Every matrix that goes to a GPU buffer passes through here; the
    // matrices the CPU keeps for picking, projection of overlays and the like stay in OpenGL
    // convention, so nothing on the CPU side knows which backend is running.
    QMatrix4x4 forBackend(const QMatrix4x4 &glMatrix) const
    {
        return m_rhi ? m_rhi->clipSpaceCorrMatrix() * glMatrix : glMatrix;
    }
    void emitCameraStateChangedIfNeeded();
    // World-space bbox over all visible meshes' full geometry (not gated on the
    // bbox-display toggle). Used for camera framing and far-plane clipping.
    // shownBoxesOnly: only the layers whose bounding box is drawn.
    bool computeWorldSceneBBox(QVector3D &minCorner, QVector3D &maxCorner, bool shownBoxesOnly = false) const;
    void updateBoundingBoxCornersOverlay();
    // `viewportRect` is where the frame was drawn inside the render target, in device
    // pixels: the labels follow projected world positions, so they need the tile's origin
    // as well as its size.
    void updateBoundingBoxCornersOverlayPlacement(
        const QMatrix4x4 &mvp,
        const QMatrix4x4 &view,
        const QRect &viewportRect);
    void updateQualityHistogramOverlay();
    // The fixed color map range belongs to the scalar it was set for, by name: when the
    // scalar the histogram shows becomes another, by Set Current Scalar or by another layer
    // becoming current, the range set for that one comes back, or the sampled range.
    void syncFixedRangeToScalarName();
    // Whether the quality histogram claims real space on the right of the view (rather than
    // floating over it): only in Scene3D, and only once there is a current mesh for it to
    // describe -- matching updateQualityHistogramOverlay()'s own conditions for showing
    // something at all, short of the "not enough height" corner case, which just reserves a
    // few unnecessary pixels rather than misbehaving.
    bool wantsQualityHistogramPanel() const;
    // The current layer is outlined only when another layer shares its space: with a single
    // layer the outline marks nothing, and in the layer grid every layer has a tile of its
    // own. Every outline pass asks this.
    bool wantsCurrentMeshOutline() const;
    // Width of the histogram's strip in logical pixels, from the widget's own width: a
    // fraction of it clamped to a fixed pixel range. Logical, and only logical, because the
    // panel is a native widget laid out in logical pixels; evaluating the clamp in device
    // pixels as well would make the rendered strip narrower than the panel at DPR 2.
    int qualityHistogramPanelWidth() const;
    // viewportSize less the histogram's strip, if it wants one, scaled from logical pixels
    // into the caller's units (1:1 for hit-testing, the device pixel ratio for the on-screen
    // render target), so the pixels left empty are exactly the ones under the panel. What
    // viewTiles() actually tiles. An offscreen capture keeps the whole frame: the panel is
    // never part of it, and cameraShotForViewport() describes it as one full-frame camera.
    QRect sceneContentRect(const QSize &viewportSize) const;
    void updateDecoratorInfoOverlay();
    void bakeCurrentQualityMappingToVertexColor();
    // The range this view maps a mesh's per-vertex or per-face scalar through: the fixed one
    // when it is set and finite, otherwise sampledQualityRange. Every consumer -- the
    // shaders, the histogram, Bake -- reads it here, so they cannot disagree.
    RenderQualityRange qualityRange(int meshIndex, QualityElement element) const;
    // The range sampled from the finite values, with center-on-zero and percentile crop.
    // It walks the whole mesh, so it is cached by mesh content and those two settings.
    RenderQualityRange sampledQualityRange(int meshIndex, QualityElement element) const;
    // The shaders' qualityMap uniform, (scale, offset) for per-vertex values in xy and for
    // per-face values in zw, and edgeQualityMap, for per-edge values in xy: for whichever
    // scalars `settings` draws.
    struct QualityMapping {
        QVector4D vertexFace;
        QVector4D edge;
    };
    QualityMapping qualityMapping(int meshIndex, const PerMeshRenderSettings &settings) const;
    // Runs Trim Surface by Plane on the current layer with the plane this view
    // is showing, then turns the clipping plane off so what is on screen is the
    // geometry rather than a view of it.
    void applyClipPlaneToCurrentLayer();
    void updateUvScaleOverlay(
        const QMatrix4x4 &mvp,
        const QSize &pixelSize,
        bool showUvReference);
    MeshRenderMode defaultRenderModeForMesh(int meshIndex) const;
    void syncPerMeshRenderModesWithDocument();
    MeshRenderMode renderModeForMesh(int meshIndex) const;
    MeshRenderMode *mutableRenderModeForMesh(int meshIndex);
    void setCurrentMeshSettings(const PerMeshRenderSettings &next);
    void syncOverlaySettingsToCurrentMesh();
    void refreshColorSourceAvailability();
    void ensureRenderResources();
    // Sized points (the points pass, its radiance-scaling twin, depth picking, decorator markers,
    // selected vertices) are point primitives, or screen-aligned quads where the backend cannot
    // size a point: Direct3D draws every point one pixel across. The render.pointPrimitive
    // preference chooses; by default, quads only where needed, native points being faster.
    bool wantPointQuads() const;
    // A sized-point shader of either kind: name is e.g. "overlay_points.vert".
    QShader loadPointShader(const QString &name) const;
    // Topology and vertex input of a sized-point pipeline: one vertex per point, or one
    // instance per point drawn as a 4-vertex strip.
    void setPointGeometry(QRhiGraphicsPipeline *pipeline, QRhiVertexInputLayout layout) const;
    void drawPoints(QRhiCommandBuffer *cb, quint32 count, quint32 first = 0) const;
    void ensureCurrentMeshMaskResources(const QSize &pixelSize);
    void ensureDepthPickResources(const QSize &pixelSize);
    void ensureRsGradResources(const QSize &pixelSize);
    void prepareDirtyBuffers(QRhiCommandBuffer *cb);
    void updateQualityColorMapLut(QRhiResourceUpdateBatch *&batch);
    void ensureMeshGpu(
        QRhiCommandBuffer *cb,
        int meshIndex,
        MeshGpuResourceCache::FillVariant fillVariant,
        MeshGpuResourceCache::PointVariant pointVariant,
        const MeshGpuResourceCache::Needs &needs,
        bool wireRespectFaux,
        // Build from m_uvLayout, the layer's texture group in UV space, instead of the layer.
        bool uvLayout = false);
    void prepareDirtyBuffers(
        QRhiCommandBuffer *cb,
        const RenderFramePassRequests &requests,
        int currentMeshIndex,
        bool drawCurrentMeshHighlight);
    quint32 uploadMainUbuf(
        QRhiCommandBuffer *cb,
        const QMatrix4x4 &mvp,
        const QMatrix4x4 &modelView,
        const QMatrix3x3 &normalMat,
        const PerMeshRenderSettings &settings,
        const QSize &pixelSize,
        bool enableLighting,
        const QVector3D &lightDir = QVector3D(0.0f, 0.0f, 1.0f),
        MainUbufMaterialOverrides materialOverrides = MainUbufMaterialOverrides{},
        quint32 offset = 0,
        float pickId = 0.0f,
        // Default zero = no clipping, which is what UV mode wants.
        const QVector4D &localClipPlane = QVector4D(),
        // The matrices were built for an orthographic view; see writeMainStyleToUbuf.
        bool orthographic = false,
        const QualityMapping &qualityMap = {});
    quint32 uploadMainUbufForMesh(
        QRhiCommandBuffer *cb,
        int meshIndex,
        const QMatrix4x4 &proj,
        const QMatrix4x4 &view,
        const PerMeshRenderSettings &meshSettings,
        const QSize &pixelSize,
        bool enableLighting,
        const QVector3D &lightDir = QVector3D(0.0f, 0.0f, 1.0f),
        MainUbufMaterialOverrides materialOverrides = MainUbufMaterialOverrides{},
        quint32 offset = 0,
        float pickId = 0.0f);
    SceneFillFramePlan buildSceneFillFramePlan(
        const RenderFrameRequest &request);
    RenderFramePlan buildRenderFramePlan(
        const RenderFrameRequest &request);
    // `onlyMeshIndex` >= 0 restricts the frame to that single layer, which is what a grid
    // tile draws; -1 collects every visible layer, which is the overlay arrangement.
    RenderFramePassRequests collectRenderFramePassRequests(int onlyMeshIndex) const;
    void planSimpleBufferPasses(
        const RenderFramePassRequests &requests,
        RenderFramePlan &plan);
    void planRasterBackplatePasses(
        const RenderFramePassRequests &requests,
        RenderFramePlan &plan);
    void planRasterProjectedPasses(
        const RenderFramePassRequests &requests,
        RenderFramePlan &plan);
    // Resolved once per frame from the settings, the visible scene's bounds and the
    // camera, then transformed into each layer's own space as its uniforms are written.
    // Zero when clipping is off, which every shader reads as "keep everything".
    void updateFrameClipPlane();
    QVector4D localClipPlaneFor(int meshIndex) const;
    // The plane's own wireframe. Not clipped by itself -- it is the instrument, not the
    // scene -- so it rides the line-gizmo pipeline the peer cameras already use.
    void planClipPlanePass(RenderFramePlan &plan);
    void renderSceneSolidCut(QRhiCommandBuffer *cb, const RenderFramePlan &plan);
    // Ctrl+Shift+wheel slides the plane along its normal and Alt+drag tips it. Both turn
    // clipping on if it is off, because that is how anyone finds the feature.
    bool slideClipPlane(float steps);
    bool tipClipPlane(const QPointF &delta);
    QString clipPlaneStatusText() const;

    // Built before the frame's projection is, because the projection has to be wide
    // enough to hold the result -- see viewFrustumFarDistance.
    void rebuildViewFrustumGizmos();
    // Distance from the eye, along the view direction, of the farthest gizmo point;
    // 0 when there is nothing to draw.
    float viewFrustumFarDistance(const QMatrix4x4 &view) const;
    // What the reference grid needs of this frame: its plane, the point on it nearest the orbit
    // centre, how far from the eye that is, and the radius the grid fades out by. Inactive when
    // the grid is off, or the view is not a 3D scene.
    struct FrameGrid {
        bool active = false;
        ViewGridPlane plane;
        QVector3D center;
        float depth = 0.0f;
        float halfSize = 0.0f;
        float unitsPerPixel = 1.0f;
    };
    FrameGrid computeFrameGrid(const QMatrix4x4 &view, float aspect, int pixelHeight) const;
    // The scene's projection for a tile of the given aspect: the camera's, with its depth range
    // opened as far as the peer-view glyphs and the grid plane need. A perspective view cannot
    // show what is behind its eye and lets the grid's far reaches go; an orthographic one has
    // no reason not to include the plane, wherever the scene is relative to the origin.
    QMatrix4x4 sceneProjection(float aspect, const QMatrix4x4 &view, const FrameGrid &grid) const;
    // The matching near distance, infinite when there is no gizmo to hold; see
    // ViewTrackball::projectionMatrix.
    float viewFrustumNearDistance(const QMatrix4x4 &view) const;
    void planViewFrustumPasses(RenderFramePlan &plan);
    void planDecoratorPasses(
        const RenderFramePassRequests &requests,
        RenderFramePlan &plan);
    void planSelectionPasses(
        const RenderFramePassRequests &requests,
        RenderFramePlan &plan);
    // The translucent red every selected element is drawn in.
    static constexpr float kSelectionColor[4] = { 1.0f, 0.0f, 0.0f, 0.5f };
    // Takes every tile's plan at once: the radiance-scaling prepass clears its gradient
    // buffer when it opens a pass, and QRhi has no way to open one without clearing, so
    // running it per tile would wipe the tiles already drawn.
    void renderRadianceScalingPrepass(
        QRhiCommandBuffer *cb,
        const std::vector<RenderFramePlan> &plans);
    void renderGeometryPrepass(QRhiCommandBuffer *cb,
                               const std::vector<RenderFramePlan> &plans, bool writeNormals);
    // The opaque fills, or (transparent) those below full opacity, drawn after them.
    void renderSceneFillPass(
        QRhiCommandBuffer *cb,
        const RenderFramePlan &plan,
        bool transparent);
    void renderSceneRasterBackplates(
        QRhiCommandBuffer *cb,
        const RenderFramePlan &plan);
    void renderSceneRasterProjected(
        QRhiCommandBuffer *cb,
        const RenderFramePlan &plan);
    void drawSceneBufferItem(
        QRhiCommandBuffer *cb,
        const RenderFramePlan &plan,
        const SceneBufferDrawItem &item,
        QRhiGraphicsPipeline *pipeline,
        const PerMeshRenderSettings &settings,
        QRhiShaderResourceBindings *srb,
        bool points = false,
        bool writeNormals = false);
    // Only the items of layers whose fill is (or is not) transparent: those are drawn after
    // the transparent fills, the others before the solid cut, see the main pass draw order.
    void renderSceneBufferItems(
        QRhiCommandBuffer *cb,
        const RenderFramePlan &plan,
        const std::vector<SceneBufferDrawItem> &items,
        bool transparentFill);
    // The points of a layer, which radiance scaling reads like its surface.
    void renderScenePointItems(
        QRhiCommandBuffer *cb,
        const RenderFramePlan &plan,
        bool transparentFill);
    void renderSceneDecoratorItems(
        QRhiCommandBuffer *cb,
        const RenderFramePlan &plan);
    void renderSceneSelectionItems(
        QRhiCommandBuffer *cb,
        const RenderFramePlan &plan);
    void startCenterAnimation(const QVector3D &targetCenter);
    void cancelCenterAnimation();
    void advanceCenterAnimation();
    // Moves the camera to `target`: orbiting about the centre, as an axis snap does, or with
    // `aboutEye` turning about the eye, which stays where it is throughout. The field of view
    // changes by equal ratios, as a zoom does.
    void startCameraAnimation(const ViewTrackball::State &target, bool aboutEye, int durationMs);
    void advanceCameraAnimation();
    void cancelCameraAnimation();
    void updateCameraFrameIfNeeded();
    void ensureVisibilitySize();
    // What every change to the layer list or a layer's contents needs: a pick in flight named
    // an index that may now hold another layer, and everything derived from the layers is redone.
    void onLayersChanged(bool refitUv);
    int fillGpuVariantIndexForSettings(const PerMeshRenderSettings &settings) const;
    int pointGpuVariantIndexForSettings(const PerMeshRenderSettings &settings) const;
    // farSideOnly culls the front faces instead: the first of the two draws of a blended fill.
    QRhiGraphicsPipeline *fillPipelineForSettings(
        const PerMeshRenderSettings &settings, bool farSideOnly = false);
    QRhiGraphicsPipeline *wirePipelineForSettings(const PerMeshRenderSettings &settings);
    QRhiGraphicsPipeline *edgesPipelineForSettings(const PerMeshRenderSettings &settings);
    QRhiGraphicsPipeline *fatEdgesPipelineForSettings(const PerMeshRenderSettings &settings);
    QRhiShaderResourceBindings *shaderResourcesForFillTextures(
        QRhiTexture *baseColorTexture,
        QRhiTexture *normalTexture,
        QRhiTexture *occlusionTexture,
        QRhiTexture *roughnessTexture,
        bool nearest = false);
    QRhiShaderResourceBindings *shaderResourcesForTexture(QRhiTexture *texture);
    struct DynamicUbufAllocator {
        quint32 stride = 0;
        quint32 nextOffset = 0;
        int capacity = 0;

        quint32 byteSize() const
        {
            return stride * quint32(capacity > 0 ? capacity : 0);
        }
    };
    void resetDynamicUbufAllocators();
    quint32 allocateDynamicUbufOffset(DynamicUbufAllocator &allocator, const char *debugName);
    void setShaderResourcesWithOffset(
        QRhiCommandBuffer *cb,
        QRhiShaderResourceBindings *srb,
        quint32 offset);
    QRhiTexture *resolveSelectedPbrTexture(
        int meshIndex,
        int textureIndex,
        const MeshGpuResourceCache::FillPassView &fillView) const;
    // Both render scene geometry into a full-target offscreen buffer, so both need the
    // tile: what to project with, where to put it, and which layers belong in it.
    // The pick projects with `proj` and `view`, the camera the tile is drawn with: the
    // trackball's in the 3D scene, the raster's, panned and zoomed, in the raster view.
    void executePendingDepthPick(
        QRhiCommandBuffer *cb,
        const QSize &pixelSize,
        const ViewTile &tile,
        const QMatrix4x4 &proj,
        const QMatrix4x4 &view);
    void renderCurrentMeshMask(
        QRhiCommandBuffer *cb,
        const QSize &pixelSize,
        const ViewTile &tile);
    void processCurrentMeshMask(QRhiCommandBuffer *cb, const QSize &pixelSize);
    void drawCurrentMeshDebugView(QRhiCommandBuffer *cb, const QSize &pixelSize);
    void drawCurrentMeshOutline(QRhiCommandBuffer *cb, const QSize &pixelSize);
    // Writes the frame's environment lighting (binding 6) and, when a PBR fill is drawn and the
    // selected map changed, uploads the map's lighting into the cube map.
    void updateEnvironmentLighting(QRhiResourceUpdateBatch *updates, const QMatrix4x4 &view, bool pbrDrawn);
    // The rotation part of a view matrix, from the scene's frame to view space, its scale and
    // translation dropped.
    static QQuaternion viewRotation(const QMatrix4x4 &view);
    // From view space to the environment map's frame: the inverse of `view`'s rotation alone
    // (the map is infinitely far, and fixed to the scene), then of environmentOrientation.
    QMatrix4x4 viewToEnvironment(const QMatrix4x4 &view) const;
    // Loads the selected environment map into m_environmentTexture if it is not there already;
    // false when there is no usable map, and the background falls back to the gradient.
    bool ensureEnvironmentTexture(QRhiResourceUpdateBatch *updates);
    void releaseEnvironmentTexture();
    // Points the backdrop's bindings at the environment texture, or at a placeholder.
    bool updateSceneBackgroundBindings();
    // Fills one backdrop record: the gradient's colours, and for an environment background
    // the ray mapping of `plan` drawn over `drawnRect` (target pixels, y down).
    void writeBackdropRecord(
        float *record,
        const RenderFramePlan *plan,
        const QRect &drawnRect,
        bool environment) const;
    void prepareToolDepthCuedLines(
        QRhiResourceUpdateBatch *&updates,
        const QMatrix4x4 &mvp,
        const QSize &pixelSize);
    void drawToolDepthCuedLines(QRhiCommandBuffer *cb);
    void syncRasterCacheWithDocument();
    void ensureRasterResources(
        QRhiCommandBuffer *cb,
        const RenderFramePassRequests &requests);
    // How far in front of a raster's camera its frustum glyph reaches: a share of the scene's
    // size, the same for every raster.
    float rasterFrustumDepth() const;
    // A raster camera's frustum glyph as world-space line segments, two points each; empty if
    // the camera cannot be drawn. What the view draws and what a click is tested against.
    std::vector<QVector3D> rasterFrustumSegments(const CameraShot &shot, float depth) const;
    QSize currentRasterImageSize() const;
    QVector2D rasterScreenToImage(
        const QPointF &screenPos,
        const QSize &pixelSize) const;
    void resetRasterView();
    void syncUvCacheWithDocument();
    void syncUvTextureGroupUi();
    void layoutUvTextureGroupUi();
    int activeUvTextureGroup() const;
    bool meshHasParametrization(int meshIndex) const;
    bool ensureUvLayout(int meshIndex);
    void fitUvViewToCurrentMesh(const QSize &pixelSize);
    void renderParametrization(QRhiCommandBuffer *cb);

    Document *m_doc;
    InteractiveTool *m_activeTool = nullptr; // not owned; owned by MainWindow
    // When true, a tool is active but the mouse temporarily drives the camera
    // (Tab toggles it). The tool stays engaged; only input routing changes.
    bool m_toolSuspended = false;
    // False while another view is current: the owning view keeps the tool but
    // routes the mouse to the camera until it becomes current again.
    bool m_toolOwnerIsCurrent = true;
    ToolStrip *m_toolStrip = nullptr; // the active tool's name, state and controls, along the bottom
    QWidget *m_toolOverlayWidget = nullptr; // transparent screen-space tool drawing
    QWidget *m_statePreview = nullptr;      // StatePreviewOverlay, made on first use
    // The tool receives mouse input only when owned-here, current, supported, and not suspended.
    bool toolLive() const;
    void applyToolCursor(); // sets the cursor for the current tool/suspend state
    void updateToolStrip();  // brings the tool strip up to date with the tool and its state
    void cancelGestureOrExitTool();
    // Tab, from the key or the strip: the mouse goes to the camera, or back to the tool.
    void toggleToolSuspended();
    // A control of the active tool, from its button in the strip or from its key.
    void triggerToolControl(const QString &id, Qt::KeyboardModifiers modifiers);
    // The control a key press reaches, or an empty id. See keyPressEvent.
    QString toolControlForKey(const QKeyEvent &e) const;
    void invalidateToolPick(); // reject pending/in-flight asynchronous tool picks
    // Distinguishes a double-click recenter pick from a tool-requested pick that
    // shares the same depth-pick machinery.
    enum class PickPurpose { Recenter, Tool, CurrentLayer };
    void scheduleDepthPick(QPoint pixel, PickPurpose purpose);
    PickPurpose m_depthPickPurpose = PickPurpose::Recenter;
    QRhi *m_rhi = nullptr;
    std::function<std::vector<PeerViewCamera>()> m_peerViewCameraProvider;
    mutable std::vector<float> m_viewFrustumVertices;
    // World bounds of the peer-camera gizmos planned this frame, so the frame can
    // widen its own depth range to contain them -- otherwise the view clips the very
    // thing it is drawing. See planViewFrustumPasses and depthRangeForFrame.
    QVector4D m_frameClipPlane;
    std::vector<float> m_clipPlaneGizmoVertices;
    std::unique_ptr<QRhiBuffer> m_clipPlaneGizmoVbuf;
    std::unique_ptr<QRhiBuffer> m_clipPlaneGizmoUbuf;
    std::unique_ptr<QRhiShaderResourceBindings> m_clipPlaneGizmoSrb;
    // Solid cut: the clipped surfaces counted into the stencil by winding (back faces +1,
    // front faces -1), then the plane drawn wherever the count says the cut is inside
    // something. See renderSceneSolidCut.
    std::unique_ptr<QRhiGraphicsPipeline> m_clipCountPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_clipCapPipeline;
    std::unique_ptr<QRhiBuffer> m_clipCapVbuf;
    std::unique_ptr<QRhiBuffer> m_clipCapUbuf;
    std::unique_ptr<QRhiShaderResourceBindings> m_clipCapSrb;
    mutable QVector3D m_viewFrustumBoundsMin;
    mutable QVector3D m_viewFrustumBoundsMax;
    mutable bool m_viewFrustumBoundsValid = false;
    mutable size_t m_viewFrustumCount = 0;
    mutable std::unique_ptr<QRhiBuffer> m_viewFrustumVbuf;
    mutable std::unique_ptr<QRhiBuffer> m_viewFrustumUbuf;
    mutable std::unique_ptr<QRhiShaderResourceBindings> m_viewFrustumSrb;
    // True when the mesh's bounding box is wholly inside the sphere the trackball frames.
    // Drives the "when the new mesh is off-screen" reframe preference.
    bool meshFitsInCurrentFrame(int index) const;

    // Set only for the duration of an offscreen capture asking for a transparent
    // background: the colour buffer is cleared to alpha 0 and the gradient quad is skipped,
    // so the scene lands on nothing instead of on the viewport's own backdrop.
    bool m_captureTransparentBackground = false;
    // Set only for the duration of an offscreen capture, whatever its background: see
    // sceneContentRect().
    bool m_offscreenCaptureActive = false;

    bool m_reframeCameraRequested = true;
    bool m_resetTrackballRequested = false;
    bool m_centerAnimActive = false;
    QVector3D m_centerAnimStart;
    QVector3D m_centerAnimTarget;
    QElapsedTimer m_centerAnimTimer;
    int m_centerAnimDurationMs = 200;
    bool m_cameraAnimActive = false;
    bool m_cameraAnimAboutEye = false;
    ViewTrackball::State m_cameraAnimStart;
    ViewTrackball::State m_cameraAnimTarget;
    // Last state the animation itself wrote, so it can tell whether anything
    // else has since taken the camera over.
    ViewTrackball::State m_cameraAnimLastApplied;
    QElapsedTimer m_cameraAnimTimer;
    int m_cameraAnimDurationMs = 220;

    std::unique_ptr<QRhiBuffer> m_ubuf;
    std::unique_ptr<QRhiSampler> m_textureSampler;
    std::unique_ptr<QRhiSampler> m_textureSamplerNearest;
    std::unique_ptr<QRhiSampler> m_rasterSampler;
    // The colormap LUT needs ClampToEdge, not the Repeat of m_textureSampler: it is a
    // 1D ramp sampled at the normalized scalar, and the ends of that range land
    // exactly on the texture edges. See ensureResources().
    std::unique_ptr<QRhiSampler> m_qualityColorMapSampler;
    std::unique_ptr<QRhiTexture> m_fallbackTexture;
    bool m_fallbackTextureUploadPending = false;
    std::unique_ptr<QRhiTexture> m_fallbackNormalTexture;
    bool m_fallbackNormalTextureUploadPending = false;
    std::unique_ptr<QRhiTexture> m_fallbackOcclusionTexture;
    bool m_fallbackOcclusionTextureUploadPending = false;
    std::unique_ptr<QRhiTexture> m_fallbackRoughnessTexture;
    bool m_fallbackRoughnessTextureUploadPending = false;
    std::unique_ptr<QRhiTexture> m_qualityColorMapTexture;
    bool m_qualityColorMapTextureUploadPending = false;
    QString m_qualityColorMapTextureMapId;
    bool m_qualityColorMapTextureInverted = false;
    bool m_qualityColorMapTextureIsolinesEnabled = false;
    int m_qualityColorMapTextureIsolineCount = 0;
    DynamicUbufAllocator m_mainUbufAllocator;
    std::unique_ptr<QRhiShaderResourceBindings> m_srb;
    // One record per backdrop draw, at dynamic offsets: the view's (shared by its tiles), then
    // each loupe's, up to kBackdropLoupeRecords; see writeBackdropRecord().
    std::unique_ptr<QRhiBuffer> m_sceneBackgroundUbuf;
    std::unique_ptr<QRhiShaderResourceBindings> m_sceneBackgroundSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_sceneBackgroundPipeline;
    // The environment map behind the scene, equirectangular, mipmapped for the blurred
    // background. Loaded when an environment background is first drawn, dropped when the
    // background goes back to the gradient.
    std::unique_ptr<QRhiTexture> m_environmentTexture;
    std::unique_ptr<QRhiSampler> m_environmentSampler;
    QString m_environmentTexturePath;
    // A map that failed to load is not retried every frame.
    QString m_environmentFailedPath;
    // What the PBR material is lit by: the selected map's pre-filtered cube map and its SH
    // irradiance (EnvironmentRegistry::lighting), or a neutral gray when there is no map. The
    // texture is made once and only its contents change, so the bindings that hold it stay valid.
    std::unique_ptr<QRhiBuffer> m_environmentLightUbuf;
    std::unique_ptr<QRhiTexture> m_environmentCube;
    std::unique_ptr<QRhiSampler> m_environmentCubeSampler;
    // The map the cube holds; empty for the neutral gray, null until anything is uploaded.
    std::optional<QString> m_environmentCubePath;
    std::array<std::array<float, 3>, 9> m_environmentSh {};
    // A map whose lighting could not be computed is not tried again every frame.
    QString m_environmentLightingFailedPath;
    std::unique_ptr<QRhiBuffer> m_rasterBackplateUbuf;
    std::unique_ptr<QRhiShaderResourceBindings> m_rasterBackplateFallbackSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_rasterBackplatePipeline;
    std::unique_ptr<QRhiBuffer> m_rasterProjectedUbuf;
    DynamicUbufAllocator m_rasterProjectedUbufAllocator;
    // One slot per backplate draw: the view and a tool's loupe draw the same photo with
    // different framing in one frame, and a single slot would give both the last one's
    DynamicUbufAllocator m_rasterBackplateUbufAllocator;
    std::unique_ptr<QRhiShaderResourceBindings> m_rasterProjectedFallbackSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_rasterProjectedPipeline;
    struct RasterGpu {
        std::uint64_t imageRevision = 0;
        int planeIndex = -1;
        QSize size;
        std::unique_ptr<QRhiTexture> texture;
        std::unique_ptr<QRhiShaderResourceBindings> backplateSrb;
        std::unique_ptr<QRhiShaderResourceBindings> projectedSrb;
        std::unique_ptr<QRhiBuffer> projectedVbuf;
        int projectedVertexCount = 0;
    };
    std::unordered_map<std::uint64_t, RasterGpu> m_rastersGpu;
    struct FillTextureSetKey {
        QRhiTexture *baseColorTexture = nullptr;
        QRhiTexture *normalTexture = nullptr;
        QRhiTexture *occlusionTexture = nullptr;
        QRhiTexture *roughnessTexture = nullptr;
        bool nearest = false;

        bool operator==(const FillTextureSetKey &other) const
        {
            return baseColorTexture == other.baseColorTexture
                && normalTexture == other.normalTexture
                && occlusionTexture == other.occlusionTexture
                && roughnessTexture == other.roughnessTexture
                && nearest == other.nearest;
        }
    };
    struct FillTextureSetKeyHash {
        size_t operator()(const FillTextureSetKey &key) const noexcept
        {
            auto h = [](QRhiTexture *ptr) -> size_t {
                return std::hash<std::uintptr_t>{}(std::uintptr_t(ptr));
            };
            const size_t b = h(key.baseColorTexture);
            const size_t n = h(key.normalTexture);
            const size_t o = h(key.occlusionTexture);
            const size_t r = h(key.roughnessTexture);
            size_t seed = b;
            seed ^= n + 0x9e3779b9 + (seed << 6) + (seed >> 2);
            seed ^= o + 0x9e3779b9 + (seed << 6) + (seed >> 2);
            seed ^= r + 0x9e3779b9 + (seed << 6) + (seed >> 2);
            seed ^= (key.nearest ? size_t(1) : size_t(0)) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
            return seed;
        }
    };
    std::unordered_map<
        FillTextureSetKey,
        std::unique_ptr<QRhiShaderResourceBindings>,
        FillTextureSetKeyHash> m_textureSrbs;
    std::unordered_map<int, std::unique_ptr<QRhiGraphicsPipeline>> m_fillPipelinesByKey;
    std::unordered_map<int, std::unique_ptr<QRhiGraphicsPipeline>> m_wirePipelinesByKey;
    std::unordered_map<int, std::unique_ptr<QRhiGraphicsPipeline>> m_edgesPipelinesByKey;
    std::unordered_map<int, std::unique_ptr<QRhiGraphicsPipeline>> m_fatEdgesPipelinesByKey;
    std::unique_ptr<QRhiGraphicsPipeline> m_bboxPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_pointsPipeline;
    // Whether the sized-point pipelines were built as quads (wantPointQuads).
    bool m_pointQuads = false;
    std::array<std::unique_ptr<QRhiBuffer>, RenderWidgetInternal::kDecoratorSlotCount> m_decoratorUbufs;
    std::array<DynamicUbufAllocator, RenderWidgetInternal::kDecoratorSlotCount> m_decoratorUbufAllocators;
    std::array<std::unique_ptr<QRhiShaderResourceBindings>, RenderWidgetInternal::kDecoratorSlotCount> m_decoratorSrbs;
    std::unique_ptr<QRhiGraphicsPipeline> m_decoratorPipeline;
    std::unique_ptr<QRhiBuffer> m_selectionUbuf;
    DynamicUbufAllocator m_selectionUbufAllocator;
    std::unique_ptr<QRhiShaderResourceBindings> m_selectionSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_selectionFacesPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_selectionVerticesPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_selectionEdgesPipeline;
    std::unique_ptr<QRhiBuffer> m_decoratorFatUbuf;
    DynamicUbufAllocator m_decoratorFatUbufAllocator;
    std::unique_ptr<QRhiShaderResourceBindings> m_decoratorFatSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_decoratorFatPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_decoratorPointPipeline;
    std::array<std::unique_ptr<QRhiBuffer>, 2> m_toolLineUbufs;
    std::unique_ptr<QRhiBuffer> m_toolLineVbuf;
    std::array<std::unique_ptr<QRhiShaderResourceBindings>, 2> m_toolLineSrbs;
    std::unique_ptr<QRhiGraphicsPipeline> m_toolLineHiddenPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_toolLineVisiblePipeline;
    int m_toolLineVertexCount = 0;
    // Radiance Scaling gradient buffer (pass 1 pre-pass)
    // Set only during the synchronous QRhiWidget::grabFramebuffer call.
    QRhiReadbackResult *m_snapshotDepthReadback = nullptr;
    bool m_snapshotNormals = false;
    std::unique_ptr<QRhiTexture> m_rsGradTexture;          // RGBA32F (gx,gy,logZ,linearZ)
    std::unique_ptr<QRhiRenderBuffer> m_rsGradDepth;
    std::unique_ptr<QRhiTextureRenderTarget> m_rsGradRt;
    std::unique_ptr<QRhiRenderPassDescriptor> m_rsGradRp;
    std::unique_ptr<QRhiShaderResourceBindings> m_rsGradSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_rsGradPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_rsGradPointsPipeline;   // the same, for point clouds
    QSize m_rsGradSize;

    std::unique_ptr<QRhiTexture> m_depthPickTexture;    std::unique_ptr<QRhiRenderBuffer> m_depthPickDepth;
    std::unique_ptr<QRhiTextureRenderTarget> m_depthPickRt;
    std::unique_ptr<QRhiRenderPassDescriptor> m_depthPickRp;
    QSize m_depthPickSize;
    std::unique_ptr<QRhiShaderResourceBindings> m_depthPickSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_depthPickFillPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_depthPickPointsPipeline;
    bool m_depthPickPending = false;
    bool m_depthPickInFlight = false;
    int  m_depthPickSequence = 0;       /* monotonically incremented on each new pick */
    QPoint m_depthPickPos;
    std::unique_ptr<QRhiReadbackResult> m_depthPickReadbackResult;
    // A pick whose readback has not reported back blocks every later pick, so one that never
    // does would leave the view without double-click recentering for good. It is given up
    // on after kDepthPickTimeoutMs; QRhi still holds the abandoned result, so that stays
    // alive here until it reports, or until the QRhi goes.
    static constexpr qint64 kDepthPickTimeoutMs = 1000;
    QElapsedTimer m_depthPickSubmitted;
    quint64 m_depthPickToken = 0;       /* names the readback in flight; changes when one is abandoned */
    std::vector<std::unique_ptr<QRhiReadbackResult>> m_abandonedDepthPickResults;
    bool m_depthPickResourcesReported = false;
    std::unique_ptr<QRhiTexture> m_currentMaskTexture;
    std::unique_ptr<QRhiRenderBuffer> m_currentMaskDepth;
    std::unique_ptr<QRhiTextureRenderTarget> m_currentMaskRt;
    std::unique_ptr<QRhiRenderPassDescriptor> m_currentMaskRp;
    std::unique_ptr<QRhiTexture> m_currentMaskBaseTexture;
    std::unique_ptr<QRhiTextureRenderTarget> m_currentMaskBaseRt;
    std::unique_ptr<QRhiRenderPassDescriptor> m_currentMaskBaseRp;
    std::unique_ptr<QRhiTexture> m_currentMaskWorkTexture;
    std::unique_ptr<QRhiTextureRenderTarget> m_currentMaskWorkRt;
    std::unique_ptr<QRhiRenderPassDescriptor> m_currentMaskWorkRp;
    QSize m_currentMaskSize;
    std::unique_ptr<QRhiGraphicsPipeline> m_currentMaskFillPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_currentMaskFillDepthOnlyPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_currentMaskEdgesPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_currentMaskEdgesDepthPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_currentMaskEdgesDepthOnlyPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_currentMaskFatEdgesDepthOnlyPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_currentMaskPointsPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_currentMaskPointsDepthOnlyPipeline;
    std::unique_ptr<QRhiBuffer> m_maskMorphCopyUbuf;
    std::unique_ptr<QRhiBuffer> m_maskMorphDilateUbuf;
    std::unique_ptr<QRhiBuffer> m_maskMorphErodeUbuf;
    std::unique_ptr<QRhiSampler> m_maskMorphSampler;
    std::unique_ptr<QRhiShaderResourceBindings> m_maskMorphMaskToBaseSrb;
    std::unique_ptr<QRhiShaderResourceBindings> m_maskMorphMaskToWorkSrb;
    std::unique_ptr<QRhiShaderResourceBindings> m_maskMorphWorkToMaskSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_maskMorphToBasePipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_maskMorphToWorkPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_maskMorphWorkToMaskPipeline;
    std::unique_ptr<QRhiBuffer> m_outlineExtractUbuf;
    std::unique_ptr<QRhiShaderResourceBindings> m_outlineExtractSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_outlineExtractPipeline;
    std::unique_ptr<QRhiBuffer> m_maskDebugUbuf;
    std::unique_ptr<QRhiShaderResourceBindings> m_maskDebugBaseSrb;
    std::unique_ptr<QRhiShaderResourceBindings> m_maskDebugWorkSrb;
    std::unique_ptr<QRhiShaderResourceBindings> m_maskDebugMaskSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_maskDebugPipeline;
    std::unique_ptr<QRhiBuffer> m_outlineUbuf;
    std::unique_ptr<QRhiSampler> m_outlineSampler;
    std::unique_ptr<QRhiShaderResourceBindings> m_outlineSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_outlinePipeline;
    // The reference grid (see viewgrid.h): one quad, ruled by its fragment shader.
    std::unique_ptr<QRhiBuffer> m_gridUbuf;
    std::unique_ptr<QRhiBuffer> m_gridVbuf;
    std::unique_ptr<QRhiShaderResourceBindings> m_gridSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_gridPipeline;
    std::unique_ptr<QRhiBuffer> m_trackballGizmoUbuf;
    std::unique_ptr<QRhiBuffer> m_trackballGizmoVbuf;
    std::unique_ptr<QRhiShaderResourceBindings> m_trackballGizmoSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_trackballGizmoPipeline;
    int m_trackballGizmoVertexCount = 0;
    // Light gizmo (shown during Ctrl+Shift drag)
    // Headlight rotation state
    QQuaternion m_lightRotation;     // rotates view-space (0,0,1) to current light dir
    bool m_lightDragActive = false;
    bool m_environmentDragActive = false;   // the same drag, turning the environment
    QPointF m_lightDragLastPos;
    bool m_clipPlaneDragActive = false;
    QPointF m_clipPlaneDragLastPos;
    // The plane's grid is in the way once the cut is placed, so it shows while the plane
    // is being moved and for a moment after -- the same dwell the status overlay uses.
    // clipPlaneShowPlane overrides it and keeps the grid up for good.
    QTimer *m_clipPlaneGizmoDwellTimer = nullptr;
    // The tile a camera drag started in, in logical pixels. Every tile shares one camera,
    // but the arcball is sized to the viewport it is dragged in, so the tile is latched at
    // press: dragging out of it keeps the rotation the gesture started with.
    QRect m_navigationTileRect;
    RenderSettings m_renderSettings;
    RenderOverlayPanel *m_overlayPanel = nullptr;
    ViewAxisGizmo *m_axisGizmo = nullptr;
    LightGizmo *m_lightGizmo = nullptr;
    QWidget *m_currentViewIndicator = nullptr;
    bool m_currentViewHighlighted = false;
    bool m_isCurrentView = false;
    // A plain left press that may turn out to be a click -- released without moving -- which
    // makes the layer under the cursor current. Cleared by a move beyond the drag distance.
    bool m_layerClickCandidate = false;
    QPoint m_layerClickPressPos;
    // The click's pick waits out the double-click interval: a double click recenters and must
    // not change the current layer, and until the interval is over a click may be its first half.
    QTimer *m_layerClickTimer = nullptr;
    QPoint m_layerClickPos;
    // Pooled rather than rebuilt: tiles come and go every time a layer's visibility is
    // toggled, and recreating widgets on each toggle is churn for nothing.
    std::vector<QLabel *> m_tileCaptionLabels;
    QWidget *m_currentTileIndicator = nullptr;
    QLabel *m_bboxMinCornerOverlayLabel = nullptr;
    QLabel *m_bboxMaxCornerOverlayLabel = nullptr;
    QLabel *m_bboxDimXOverlayLabel = nullptr;
    QLabel *m_bboxDimYOverlayLabel = nullptr;
    QLabel *m_bboxDimZOverlayLabel = nullptr;
    QLabel *m_qualityHistogramOverlayLabel = nullptr;
    QLabel *m_decoratorInfoOverlayLabel = nullptr;
    QLabel *m_helpOverlayLabel = nullptr;
    QLabel *m_interactionStatusOverlayLabel = nullptr;
    QTimer *m_interactionStatusOverlayTimer = nullptr;
    std::array<QLabel *, 11> m_uvScaleXTickLabels {};
    std::array<QLabel *, 11> m_uvScaleYTickLabels {};
    QVector3D m_bboxOverlayMinCorner = QVector3D();
    QVector3D m_bboxOverlayMaxCorner = QVector3D();
    bool m_bboxOverlayCornersValid = false;
    struct QualityHistogramCache {
        bool valid = false;
        QualityElement element = QualityElement::Vertex;
        QualityHistogramSource sourceSelection = QualityHistogramSource::Auto;
        bool fixedRange = false;
        bool centerOnZero = false;
        float percentileCrop = 0.0f;
        float fixedMin = 0.0f;
        float fixedMax = 1.0f;
        QString colorMapId = QStringLiteral("rainbow");
        bool invertColorMap = false;
        std::uint64_t meshId = 0;
        std::uint64_t geometryRevision = 0;
        std::uint64_t scalarRevision = 0;
        int bins = 0;
        float minQ = 0.0f;
        float maxQ = 1.0f;
        int sampleCount = 0;
        std::vector<int> counts;
    };
    QualityHistogramCache m_qualityHistogram;
    // sampledQualityRange's cache, by (meshId, element).
    struct SampledQualityRange {
        bool valid = false;
        std::uint64_t geometryRevision = 0;
        std::uint64_t scalarRevision = 0;
        bool centerOnZero = false;
        float percentileCrop = 0.0f;
        RenderQualityRange range;
    };
    mutable std::map<std::pair<std::uint64_t, QualityElement>, SampledQualityRange> m_sampledQualityRanges;
    // syncFixedRangeToScalarName's state: the scalar the settings' fixed range is for, and the
    // fixed range of each scalar it was set for before.
    struct ScalarFixedRange {
        bool fixed = false;
        float minV = 0.0f;
        float maxV = 1.0f;
    };
    QString m_fixedRangeScalarName;
    std::map<QString, ScalarFixedRange> m_fixedRangesByScalar;
    // Cached decorator counts for the current mesh (recomputed on geometry change).
    struct DecoratorCounts {
        bool valid = false;
        std::uint64_t meshId = 0;
        std::uint64_t geometryRevision = ~0ull;
        bool hasTexCoords = false;
        int boundaryEdges = 0;
        int boundaryLoops = 0;   // -1 when undefined: non-manifold edges touch the boundary
        int seamEdges = 0;
        int textureIslands = 0;
        int nonManifoldEdges = 0;
        int nonManifoldVertices = 0;
    };
    DecoratorCounts m_decoratorCounts;
    DecoratorCounts computeDecoratorCounts(int meshIndex); // vcglib topology counts
    bool m_helpOverlayVisible = false;
    bool m_lastBroadcastTrackballStateValid = false;
    ViewTrackball::State m_lastBroadcastTrackballState;
    QQuaternion m_lastBroadcastLightRotation; // the light goes with the camera to synchronized views
    QElapsedTimer m_frameTimer;
    bool m_currentMaskFromPoints = false;
    ViewTrackball m_trackball;
    ViewMode m_viewMode = ViewMode::Scene3D;
    // The current layer's active texture group laid out in UV space (ensureUvLayout): one
    // vertex per vertex and UV pair at (u, v, 0). The UV view hands it to the shared GPU cache
    // in place of the layer, under its own cache id, so every UV product is a cache product.
    struct UvLayout {
        std::uint64_t cacheId = 0;
        std::uint64_t geometryRevision = 0;
        std::uint64_t materialRevision = 0;
        std::uint64_t selectionRevision = 0;
        std::uint64_t colorRevision = 0;
        std::uint64_t scalarRevision = 0;
        int ioMask = 0;
        VCGMesh mesh;
        std::vector<int> sourceVertex; // the layer's vertex each vertex stands for
        std::vector<int> sourceFace;
        QVector2D minUv = QVector2D(0.0f, 0.0f);
        QVector2D maxUv = QVector2D(1.0f, 1.0f);
    };
    std::unique_ptr<UvLayout> m_uvLayout;
    // Every layout cache id this view has built, released with its layer.
    std::vector<std::uint64_t> m_uvLayoutCacheIds;
    std::unique_ptr<QRhiBuffer> m_uvBackgroundUbuf;
    std::unique_ptr<QRhiShaderResourceBindings> m_uvBackgroundSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_uvBackgroundPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_uvTextureFillPipeline;
    std::unique_ptr<QRhiBuffer> m_uvTextureQuadVbuf;
    int m_uvTextureQuadVertexCount = 0;
    std::unique_ptr<QRhiBuffer> m_uvAxesVbuf;
    int m_uvAxesVertexCount = 0;
    std::unique_ptr<QRhiBuffer> m_uvUnitBoxVbuf;
    int m_uvUnitBoxVertexCount = 0;
    std::array<std::unique_ptr<QRhiBuffer>, 12> m_uvLineUbufs;
    std::array<std::unique_ptr<QRhiShaderResourceBindings>, 12> m_uvLineSrbs;
    std::unordered_map<int, std::unique_ptr<QRhiGraphicsPipeline>> m_uvLinePipelinesByKey;
    QListWidget *m_uvTextureGroupList = nullptr;
    std::unordered_map<std::uint64_t, int> m_uvTextureGroupByMesh;
    std::uint64_t m_uvTextureGroupUiMeshId = 0;
    std::uint64_t m_uvTextureGroupUiGeometryRevision = 0;
    std::uint64_t m_uvTextureGroupUiMaterialRevision = 0;
    bool m_uvFitRequested = true;
    bool m_uvPanning = false;
    QPoint m_uvLastMousePos;
    float m_uvZoom = 1.0f;
    QVector2D m_uvPan = QVector2D(0.5f, 0.5f);
    bool m_rasterPanning = false;
    QPoint m_rasterLastMousePos;
    float m_rasterZoom = 1.0f;
    QVector2D m_rasterPan = QVector2D(0.5f, 0.5f);
    // A raster's opacity over the scene in the raster view, by raster id; a raster not in
    // the map is at kDefaultRasterOpacity.
    static constexpr float kDefaultRasterOpacity = 0.75f;
    std::unordered_map<std::uint64_t, float> m_rasterOpacities;
    std::vector<bool> m_meshVisibility;
    std::unordered_map<std::uint64_t, MeshRenderMode> m_meshRenderModes;
    std::unordered_map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> m_meshRenderModeRevisions;
};
