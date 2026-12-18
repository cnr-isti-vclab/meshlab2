#pragma once

#include <QColor>
#include <QMetaType>
#include <QQuaternion>
#include <QString>
#include <QVector3D>

#include "viewgridlayout.h"

enum class RenderPass {
    CurrentMesh = 0,
    BoundingBox,
    Points,
    Edges,
    Wireframe,
    Fill,
    Selection,
    DecoratorNormals,
    DecoratorBoundary,
    QualityHistogram,
    // Appended, not inserted: the pass is stored as an integer in every saved render
    // state, so renumbering the ones above it would silently reinterpret them.
    ClipPlane
};

enum class FillShading {
    Smooth = 0,
    Flat
};

// How the back of a surface is lit. Dimmed: by a light opposite to the light, at half its
// intensity, so what faces away from it is darker but not black. Same: by the light and one
// opposite to it, alike. Fancy: as Same, in two tones (bluish and pinkish), so the side a surface
// shows can be read from its colour. The values are stored in render states (JSON
// fill_back_lighting): keep their order.
enum class FillBackLighting {
    Dimmed = 0,
    Same,
    Fancy
};

// How a fill with an opacity below one is combined with what is behind it. Neither needs the
// triangles sorted: the fill is drawn after every opaque one, tested against their depth and
// writing none of its own, so all of its layers show. Blend puts it over what is behind
// (a layer of opacity a keeps 1 - a of it), exact whatever the order where the layers share
// one color, and off only by the differences in their shading. Additive adds it, which never
// depends on the order and brightens where layers pile up: an x-ray look.
enum class FillTransparency {
    Blend = 0,
    Additive
};

// What is drawn behind the scene: the two-color gradient, or the environment map
// (EnvironmentRegistry) as seen from the eye, sharp or blurred.
enum class SceneBackground {
    Gradient = 0,
    Environment,
    EnvironmentBlurred
};

enum class FillColorSource {
    Constant = 0,
    PerVertex,
    PerFace,
    PerVertexQuality,
    PerFaceQuality,
    Texture,
    PerMesh
};

// Radiance scaling is not a material: it is an option of the plain one (PlainFillParams), applied
// to its lighting. Render states from before that, which name it as material 2, are refused.
enum class FillMaterial {
    Plain = 0,
    Pbr
};

// Where one input of the PBR material comes from. Not every input takes every source: the base
// color takes Constant (the fill color), PerVertex, PerFace (the layer's colors) and Texture;
// metallic, roughness and occlusion take Scalar, the layer's scalar clamped to [0, 1] (per
// vertex when it has one, else per face); the normal takes None and Texture. The panel lists
// for each the sources it takes.
enum class FillPbrTextureSource {
    None = 0,
    Constant,
    Texture,
    PerVertex,
    PerFace,
    Scalar
};

enum class FillPbrNormalMapSpace {
    Tangent = 0,
    Object
};

// Per-material parameter sub-structs (Suggestion C).
// These group together all settings specific to one fill material so that
// render code, sync code and equality checks stay local to each material.

struct PbrFillParams {
    FillShading          shading          = FillShading::Smooth;
    FillPbrTextureSource albedoSource    = FillPbrTextureSource::Texture;
    int                  albedoIndex     = -1;
    FillPbrTextureSource normalSource    = FillPbrTextureSource::Texture;
    int                  normalIndex     = -1;
    FillPbrNormalMapSpace normalMapSpace = FillPbrNormalMapSpace::Tangent;
    FillPbrTextureSource occlusionSource = FillPbrTextureSource::Texture;
    int                  occlusionIndex  = -1;
    FillPbrTextureSource roughnessSource = FillPbrTextureSource::Texture;
    int                  roughnessIndex  = -1;
    float                normalScale       = 1.0f;
    float                occlusionStrength = 1.0f;
    float                roughnessFactor   = 1.0f;
    // None: not metallic. Constant: metallicFactor itself, for a mesh with no material of its
    // own. Texture: the material's metallic (its factor, times the metallic channel of its
    // metallic-roughness image), times metallicFactor.
    FillPbrTextureSource metallicSource    = FillPbrTextureSource::Texture;
    float                metallicFactor    = 1.0f;

    // Defined in rendersettingsjson.cpp, generated from the same field list as the
    // JSON conversions so the two cannot drift apart.
    bool operator==(const PbrFillParams &o) const;
    bool operator!=(const PbrFillParams &o) const { return !(*this == o); }
};

struct PlainFillParams {
    FillShading     shading      = FillShading::Smooth;
    FillColorSource colorSource  = FillColorSource::Constant;
    int             textureIndex = -1;
    // Radiance scaling (Vergne et al., I3D 2010): the lighting is scaled by a function of the
    // surface's curvature in screen space, so convexities brighten and concavities darken. It
    // enhances shape whatever the colour source. `rsEnhancement` is the gain of the curvature.
    // The curvature is measured in pixels, so the same
    // surface is enhanced less on a bigger render target; `rsResolutionBias` is how much of that is
    // undone: 0 leaves it (the effect is crisper the smaller the object is on screen), 1 makes the
    // strength the same whatever the resolution, relative to a view 1000 pixels high.
    bool            radianceScaling = false;
    float           rsEnhancement = 0.5f;
    float           rsResolutionBias = 0.0f;

    // Defined in rendersettingsjson.cpp, generated from the same field list as the
    // JSON conversions so the two cannot drift apart.
    bool operator==(const PlainFillParams &o) const;
    bool operator!=(const PlainFillParams &o) const { return !(*this == o); }
};

// Which way the clipping plane faces. `View` follows the camera, which is how the near
// plane behaved when it was the only way to cut into an object; the rest hold still while
// you orbit, which is the point of having a real plane.
enum class ClipPlaneAxis {
    X = 0,
    Y,
    Z,
    View,
    Custom
};

// What the clipping plane's offset is measured from. The same four references
// `create_polyline_from_planar_section` offers, so the view control and the filter describe
// a plane the same way.
enum class ClipPlaneReference {
    Origin = 0,
    Center,
    Min,
    Max
};

// How a layer's bounding box is drawn.
enum class BoundingBoxStyle {
    Box = 0,        // all twelve edges
    CornerBrackets  // three short arms at each corner, the rest of each edge left open
};

enum class PointColorSource {
    Constant = 0,
    PerVertex,
    PerVertexQuality
};

// Stored as integers in render states, so new sources go at the end.
enum class EdgeColorSource {
    Constant = 0,
    PerVertex,
    PerEdge,
    PerVertexQuality,
    PerEdgeQuality
};

enum class QualityHistogramSource {
    Auto = 0,
    VertexQuality,
    FaceQuality,
    EdgeQuality
};

// The grid drawn in the 3D view as a reference for where the origin is and how big things are:
// a plane through the origin ruled in powers of ten, the world axes in it coloured. XZ is for
// scenes that stand on Y, XY for those that stand on Z; see viewgrid.h. Not to be confused with
// LayerArrangement::Grid, the tiling of layers.
enum class ReferenceGrid {
    None = 0,
    XY,
    XZ
};

// How the visible layers share the 3D view.
enum class LayerArrangement {
    // Every visible layer drawn in one shared space, which is what a 3D viewer normally
    // does and what you want whenever the layers belong together in world coordinates.
    Overlay = 0,
    // One tile per visible layer, all tiles showing the same camera from the same angle.
    // For comparing variants of one object -- decimations, parametrizations, repairs --
    // where overlaying them just produces one unreadable pile.
    Grid
};

// What shape the tiles of the grid arrangement aim for, which together with the viewport's
// aspect decides how many columns and rows it uses.
enum class GridTileShape {
    // Square tiles, whatever the frame around them.
    Square = 0,
    // Tiles shaped like the window being looked at. A snapshot of another aspect keeps the
    // arrangement on screen, tile for tile.
    MatchWindow,
    // Tiles shaped like the image being drawn. On screen that is the window; in a snapshot
    // it is the snapshot, so a wide snapshot gets wide tiles.
    MatchSnapshot
};

enum class CurrentMeshDebugView {
    Outline = 0,
    FullMask,
    VisibleMask,
    OccludedMask,
    DilatedMask,
    ErodedMask
};

// Per-mesh rendering settings (one instance per mesh in the scene).
// Replaces the former private MeshRenderMode struct and is now a public,
// named type so that external code can manipulate per-mesh settings directly.
struct PerMeshRenderSettings {
    bool showBoundingBox = false;
    BoundingBoxStyle boundingBoxStyle = BoundingBoxStyle::Box;
    bool showPoints = false;
    bool showEdges = false;
    bool showWire = true;
    bool showFill = true;
    bool showSelection = true;
    bool showSelectionVertices = true;
    bool showSelectionFaces = true;
    // Covers both kinds of edge: the per-face edge bits of a triangle mesh, which
    // nothing else draws, and the selected VCGEdge elements of a polyline layer.
    bool showSelectionEdges = true;
    // Selected vertices are drawn as squares this many pixels across; the default comes from
    // the render.selectionPointSize preference (see RenderWidget's per-mesh defaults).
    float selectionPointSize = 6.0f;
    // Master switch for the normal decorator pass, driven by its toolbar button. As with
    // the boundary pass below, the button owns only this flag; the three sub-options are
    // the panel's own state.
    bool decoratorNormals = false;
    bool decoratorVertexNormals = true;
    bool decoratorFaceNormals = true;
    // Master switch for the boundary decorator pass, driven by its toolbar button. The
    // four flags below are the panel's own state and are never written by the button, so
    // toggling the pass off and on restores exactly what the user had selected.
    bool decoratorBoundary = false;
    bool decoratorBoundaryEdges = true;
    bool decoratorTextureSeams = true;
    bool decoratorNonManifoldEdges = true;
    bool decoratorNonManifoldVertices = true;
    // Unlike the two normal flags above this stays off by default: it needs per-vertex
    // principal-direction attributes, so it draws nothing until curvature is computed.
    bool decoratorCurvatureDir = false;
    bool pointLighting = false;
    bool wireLighting = false;
    bool wireBackfaceCulling = true;
    bool wireRespectFaux = true;
    bool fillLighting = true;
    bool fillBackfaceCulling = false;
    FillBackLighting fillBackLighting = FillBackLighting::Dimmed;
    // Whether the fill samples its textures with the nearest texel instead of filtering, to see
    // the texels themselves. Per mesh, and shared by both materials, as lighting and culling are.
    bool fillTextureNearestSampling = false;
    // 1 draws the fill opaque; below it, the fill shows what is behind it, see FillTransparency.
    float fillOpacity = 1.0f;
    FillTransparency fillTransparency = FillTransparency::Blend;
    FillMaterial fillMaterial = FillMaterial::Plain;
    PbrFillParams fillPbr;
    PlainFillParams fillPlain;
    PointColorSource pointColorSource = PointColorSource::Constant;
    EdgeColorSource edgeColorSource = EdgeColorSource::Constant;
    QColor decoratorVertexNormalColor = QColor(70, 200, 255);
    QColor decoratorFaceNormalColor = QColor(70, 255, 120);
    // Three colors for the four boundary-page decorators, all of which are on together:
    // green for boundaries, as MeshLab always had it, blue for texture seams, and one
    // red-purple for both kinds of non-manifoldness -- they are defects, and the two never
    // meet, since the vertex decorator leaves out vertices on non-manifold edges.
    QColor decoratorBoundaryEdgeColor = QColor(0, 255, 0);
    QColor decoratorTextureSeamColor = QColor(30, 120, 255);
    QColor decoratorNonManifoldEdgeColor = QColor(230, 30, 120);
    QColor decoratorNonManifoldVertexColor = QColor(230, 30, 120);
    QColor decoratorCurvatureDirPD1Color = QColor(50, 50, 220);   // max curvature direction
    QColor decoratorCurvatureDirPD2Color = QColor(220, 50, 50);   // min curvature direction
    float decoratorBoundaryWidth = 4.0f;
    QColor bboxWireColor = QColor(245, 190, 60);
    QColor pointColor = QColor(255, 191, 51);
    float pointSize = 4.0f;
    // When set, a point is a dot of pointObjectSize in the mesh's own units, so it shrinks
    // with distance like the surface around it, instead of pointSize pixels everywhere. Its
    // size on screen is still held between 1 and kMaxObjectPointPixels.
    bool pointSizeObjectSpace = false;
    // Diameter in mesh units; 0 until first used, when the view fills in an estimate of the
    // spacing between the mesh's points.
    float pointObjectSize = 0.0f;
    // The edges pass draws polyline layers, which usually sit against the dark end of the
    // background gradient; near-black made them all but invisible on arrival.
    QColor edgeColor = QColor(255, 255, 255);
    float edgeSize = 1.0f;
    QColor wireColor = QColor(15, 15, 20);
    float wireSize = 1.5f;
    QColor fillColor = QColor(230, 230, 230);

    // Defined in rendersettingsjson.cpp, generated from the same field list as the
    // JSON conversions so the two cannot drift apart.
    bool operator==(const PerMeshRenderSettings &o) const;
    bool operator!=(const PerMeshRenderSettings &o) const { return !(*this == o); }
};

Q_DECLARE_METATYPE(PerMeshRenderSettings)

// View-level (global) rendering settings shared across all meshes in the scene.
struct GlobalRenderSettings {
    ReferenceGrid referenceGrid = ReferenceGrid::None;
    LayerArrangement layerArrangement = LayerArrangement::Overlay;
    GridTileShape gridTileShape = GridTileShape::Square;
    // Where a last grid row with fewer tiles than the others sits.
    ViewGridLayout::RowAlignment gridLastRowAlignment = ViewGridLayout::RowAlignment::Center;
    // The layer name under each grid tile, on screen and in snapshots.
    bool showGridCaptions = true;
    bool highlightCurrentMesh = true;
    bool showTrackballGizmo = true;
    // Separate from showTrackballGizmo on purpose: the orbit sphere and the corner
    // orientation gizmo are two different things, and wanting one without the other is the
    // common case -- the sphere sits over the mesh, the axis gizmo sits out of the way.
    bool showAxisGizmo = true;
    bool showViewCameras = true;
    // Each visible raster's camera, drawn as its frustum in the 3D view; clicking one makes that
    // raster current.
    bool showRasterCameras = true;
    bool showBoundingBoxCorners = false;
    bool showBoundingBoxDimensions = false;
    QColor currentMeshOutlineColor = QColor(42, 160, 240);
    float currentMeshOutlineWidth = 1.0f;
    float currentMeshDilateRadius = 2.5f;
    float currentMeshErodeRadius = 1.5f;
    CurrentMeshDebugView currentMeshDebugView = CurrentMeshDebugView::Outline;
    bool settingsPanelVisible = false;
    RenderPass currentPass = RenderPass::Fill;
    bool showQualityHistogram = false;
    // Shows an on-view panel with numeric counts for the enabled boundary/seam/
    // non-manifold decorators of the current mesh. On by default: it appears only while
    // the boundary decorator is on, so turning that on is all it takes to see the counts.
    bool showDecoratorInfo = true;
    bool uvShowReferenceFrame = true;
    bool uvShowFullTexture = false;
    int uvTextureChannel = 0;
    bool uvTextureNearestSampling = false;
    QColor sceneBackgroundTopColor = QColor(0, 0, 0);
    QColor sceneBackgroundBottomColor = QColor(128, 128, 255);
    SceneBackground sceneBackground = SceneBackground::Gradient;
    // The environment map, by id (its file name without the extension). An id that is not
    // installed falls back to this default, the neutral studio, or to whatever map there is.
    QString environmentId = QStringLiteral("studio_small_09");
    // How the environment is turned in the scene: rotates a direction of the map's own frame
    // into the scene's. The environment is fixed to the scene, so it turns with the
    // trackball; this turns it relative to the scene, as the light drag does (Ctrl+Shift).
    QQuaternion environmentOrientation;
    // In stops: the radiance of the environment background and of the PBR material is
    // multiplied by 2^exposure before tone mapping.
    float environmentExposure = 0.0f;
    // How strongly the environment lights the PBR material, 1 as captured.
    float environmentIntensity = 1.0f;
    // The PBR material's headlight, a directional light from the light direction, added to the
    // environment: 1 lights a white diffuse surface facing it as a uniform environment of
    // radiance 1 does. Off by default, as the environment lights the scene from all sides;
    // without any map the PBR material is lit by a neutral gray and at least 1 of this.
    float headlightIntensity = 0.0f;
    int qualityHistogramBins = 32;
    QualityHistogramSource qualityHistogramSource = QualityHistogramSource::Auto;
    bool qualityHistogramFixedRange = false;
    bool qualityHistogramCenterOnZero = false;
    float qualityHistogramPercentileCrop = 0.01f;
    float qualityHistogramMin = 0.0f;
    float qualityHistogramMax = 1.0f;
    QString qualityHistogramColorMapId = QStringLiteral("rainbow");
    bool qualityHistogramInvertColorMap = false;
    bool qualityIsolinesEnabled = false;
    int qualityIsolineCount = 10;

    // The clipping plane. Everything on the negative side of it is cut away, in every
    // Scene3D pass including picking. Off by default; `view.nearClipRatio` is unaffected.
    bool clipPlaneEnabled = false;
    ClipPlaneAxis clipPlaneAxis = ClipPlaneAxis::View;
    QVector3D clipPlaneCustomAxis = QVector3D(0.0f, 1.0f, 0.0f);
    ClipPlaneReference clipPlaneRelativeTo = ClipPlaneReference::Center;
    // A fraction of the scene's bounding-box diagonal rather than a world distance, so the
    // slider covers a bunny and a building the same way and a saved view survives a rescale.
    float clipPlaneOffset = 0.0f;
    bool clipPlaneFlipped = false;
    // The plane's own grid is shown while it is being adjusted whatever this says; setting
    // it keeps the grid up afterwards too. Off by default, because once the cut is placed
    // the grid is in the way of the thing you cut open to look at.
    bool clipPlaneShowPlane = false;
    // Where the surface meets the plane, drawn in the fill shaders. Without it a cut
    // through a thin shell is just a hole, and it is hard to see where the plane is.
    QColor clipPlaneRimColor = QColor(255, 158, 51);
    // In pixels, so the rim reads the same at any zoom. Zero turns it off.
    float clipPlaneRimWidth = 2.0f;
    // Draw the cut as a solid face on the plane, found per pixel with a stencil winding
    // count rather than computed as geometry. The count is only exact for closed surfaces;
    // on an open one the cap is left out wherever a view ray leaves the object through a
    // hole, which is a missing face rather than a wrong one. Also decides whether the
    // viewport's Trim button closes the cut it makes.
    bool clipPlaneSolidCut = true;
    // Half transparent by default, so the inside of the solid shows through the cut; the
    // alpha is the cap's opacity.
    QColor clipPlaneSolidCutColor = QColor(200, 200, 205, 128);

    // Defined in rendersettingsjson.cpp, generated from the same field list as the
    // JSON conversions so the two cannot drift apart.
    bool operator==(const GlobalRenderSettings &o) const;
    bool operator!=(const GlobalRenderSettings &o) const { return !(*this == o); }
};

// Backward-compatibility alias so callers that still use RenderSettings keep compiling.
using RenderSettings = GlobalRenderSettings;

Q_DECLARE_METATYPE(GlobalRenderSettings)
